#include "comm_process.h"

#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <map>
#include <mutex>
#include <new>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(COMM_OS_APPLE)
#include <crt_externs.h>
#else
extern char** environ;
#endif

namespace comm
{
namespace
{
using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

#if !defined(COMM_OS_LINUX)
// Serialize this backend's forks with its pipe/fcntl sequences on platforms
// without pipe2. No mutex is touched in the child.
std::mutex g_fork_mutex;
#endif

bool Fail(ErrorCode code, ErrorCode* out_err)
{
    SetError(out_err, code);
    return false;
}

bool Succeed(ErrorCode* out_err)
{
    SetError(out_err, ErrorCode::kOk);
    return true;
}

struct Fd
{
    int value = -1;

    ~Fd()
    {
        Close();
    }

    void Close()
    {
        if (value >= 0)
        {
            close(value);
            value = -1;
        }
    }
};

struct Pipe
{
    Fd read;
    Fd write;

    int Open()
    {
        int fds[2];
#if defined(COMM_OS_LINUX)
        if (pipe2(fds, O_CLOEXEC) != 0)
#else
        if (pipe(fds) != 0)
#endif
        {
            return errno;
        }
        read.value = fds[0];
        write.value = fds[1];
        for (Fd* fd : {&read, &write})
        {
            // A host may have closed a standard descriptor before launch.
            if (fd->value <= STDERR_FILENO)
            {
                const int moved = fcntl(fd->value, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
                if (moved < 0)
                {
                    return errno;
                }
                fd->Close();
                fd->value = moved;
            }
#if !defined(COMM_OS_LINUX)
            else if (fcntl(fd->value, F_SETFD, FD_CLOEXEC) < 0)
            {
                return errno;
            }
#endif
        }
        return 0;
    }
};

bool HasNul(const std::string& value)
{
    return value.find('\0') != std::string::npos;
}

struct ExecArgs
{
    std::vector<char*> argv;
    std::vector<std::string> environment;
    std::vector<char*> envp;
    std::vector<std::string> candidates;
    std::vector<const char*> paths;
    bool search_path = false;

    bool Prepare(const std::vector<std::string>& args, const ProcessOptions& options)
    {
        if (args.empty() || args.front().empty() || HasNul(options.working_dir))
        {
            return false;
        }
        for (const std::string& arg : args)
        {
            if (HasNul(arg))
            {
                return false;
            }
            argv.push_back(const_cast<char*>(arg.c_str()));
        }
        argv.push_back(nullptr);

        std::map<std::string, std::string> env;
        if (!options.clear_env)
        {
#if defined(COMM_OS_APPLE)
            char** inherited = *_NSGetEnviron();
#else
            char** inherited = environ;
#endif
            for (; inherited != nullptr && *inherited != nullptr; ++inherited)
            {
                const std::string entry(*inherited);
                const size_t split = entry.find('=');
                if (split != std::string::npos)
                {
                    env.emplace(entry.substr(0, split), entry.substr(split + 1));
                }
            }
        }
        for (const auto& entry : options.env_overrides)
        {
            if (entry.first.empty() || HasNul(entry.first) || HasNul(entry.second) ||
                entry.first.find('=') != std::string::npos)
            {
                return false;
            }
            env[entry.first] = entry.second;
        }
        for (const auto& entry : env)
        {
            environment.push_back(entry.first + '=' + entry.second);
        }
        for (std::string& entry : environment)
        {
            envp.push_back(&entry[0]);
        }
        envp.push_back(nullptr);

        search_path = args.front().find('/') == std::string::npos;
        if (!search_path)
        {
            candidates.push_back(args.front());
        }
        else
        {
            const auto path_var = env.find("PATH");
            const std::string path = path_var == env.end() ? DefaultPath() : path_var->second;
            size_t begin = 0;
            for (;;)
            {
                const size_t end = path.find(':', begin);
                const std::string dir = path.substr(begin, end - begin);
                candidates.push_back(dir.empty() ? args.front() : dir + '/' + args.front());
                if (end == std::string::npos)
                {
                    break;
                }
                begin = end + 1;
            }
        }
        for (const std::string& path : candidates)
        {
            paths.push_back(path.c_str());
        }
        return true;
    }

    static std::string DefaultPath()
    {
        const size_t length = confstr(_CS_PATH, nullptr, 0);
        if (length == 0)
        {
            return "/bin:/usr/bin";
        }
        std::vector<char> buffer(length);
        if (confstr(_CS_PATH, buffer.data(), buffer.size()) > buffer.size())
        {
            return "/bin:/usr/bin";
        }
        return buffer.data();
    }
};

// The child uses only precomputed data and async-signal-safe functions.
int ExecChild(const char* dir, const int* captures, int error_read,
              const char* const* paths, size_t count, char* const* argv,
              char* const* envp, bool search_path)
{
    close(error_read);
    for (int i = 0; i < 2; ++i)
    {
        if (captures[2 * i] >= 0)
        {
            close(captures[2 * i]);
            if (dup2(captures[2 * i + 1], STDOUT_FILENO + i) < 0)
            {
                return errno;
            }
            close(captures[2 * i + 1]);
        }
    }
    if (*dir != '\0' && chdir(dir) < 0)
    {
        return errno;
    }

    bool denied = false;
    for (size_t i = 0; i < count; ++i)
    {
        execve(paths[i], argv, envp);
        const int error = errno;
        if (!search_path || (error != ENOENT && error != ENOTDIR && error != EACCES))
        {
            return error;
        }
        denied = denied || error == EACCES;
    }
    return denied ? EACCES : ENOENT;
}

ssize_t Read(int fd, void* buffer, size_t size)
{
    ssize_t count;
    do
    {
        count = read(fd, buffer, size);
    }
    while (count < 0 && errno == EINTR);
    return count;
}

ErrorCode DrainChunk(Fd& fd, std::string* output)
{
    char buffer[8192];
    const ssize_t count = Read(fd.value, buffer, sizeof(buffer));
    if (count < 0)
    {
        return MapErrno(errno);
    }
    if (count == 0)
    {
        fd.Close();
    }
    else if (output != nullptr)
    {
        output->append(buffer, static_cast<size_t>(count));
    }
    return ErrorCode::kOk;
}

bool ReadStream(Fd& fd, bool captured, std::string& output, ErrorCode* out_err)
{
    if (!captured)
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    output.clear();
    while (fd.value >= 0)
    {
        const ErrorCode error = DrainChunk(fd, &output);
        if (error != ErrorCode::kOk)
        {
            return Fail(error, out_err);
        }
    }
    return Succeed(out_err);
}

int PollTimeout(Clock::time_point deadline)
{
    if (deadline == Clock::time_point::max())
    {
        return -1;
    }
    const auto remaining = deadline - Clock::now();
    if (remaining <= Clock::duration::zero())
    {
        return 0;
    }
    const auto ms = std::chrono::duration_cast<Milliseconds>(remaining).count();
    return ms >= INT_MAX ? INT_MAX : static_cast<int>(ms) + 1;
}
}

struct Process::State
{
    Pipe streams[2];
    bool captured[2] = {};
    pid_t pid = 0;
    int32 exit_code = 0;
    ErrorCode wait_error = ErrorCode::kOk;

    ~State()
    {
        streams[0].read.Close();
        streams[1].read.Close();
        if (pid != 0 && Reap(WNOHANG) && pid != 0)
        {
            kill(pid, SIGKILL);
            Reap(0);
        }
    }

    bool Reap(int flags)
    {
        if (pid != 0)
        {
            int status;
            pid_t result;
            do
            {
                result = waitpid(pid, &status, flags);
            }
            while (result < 0 && errno == EINTR);
            if (result < 0)
            {
                wait_error = MapErrno(errno);
                pid = 0;
            }
            else if (result != 0 && (WIFEXITED(status) || WIFSIGNALED(status)))
            {
                exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
                pid = 0;
            }
        }
        return wait_error == ErrorCode::kOk;
    }

    bool WaitUntil(Clock::time_point deadline, int32& out_exit_code, ErrorCode* out_err)
    {
        const bool infinite = deadline == Clock::time_point::max();
        while (Reap(infinite ? 0 : WNOHANG))
        {
            if (pid == 0)
            {
                out_exit_code = exit_code;
                return Succeed(out_err);
            }
            const auto now = Clock::now();
            if (now >= deadline)
            {
                return Fail(ErrorCode::kTimedOut, out_err);
            }
            const auto next = now + Milliseconds(2);
            std::this_thread::sleep_until(next < deadline ? next : deadline);
        }
        return Fail(wait_error, out_err);
    }
};

Process::Process() = default;
Process::~Process() = default;
Process::Process(Process&& other) noexcept = default;
Process& Process::operator=(Process&& other) noexcept = default;

bool Process::Launch(const std::vector<std::string>& argv, const ProcessOptions& options,
                     ErrorCode* out_err)
{
    if (argv.empty() || argv.front().empty())
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    if (IsRunning())
    {
        return Fail(ErrorCode::kBusy, out_err);
    }

    ExecArgs args;
    if (!args.Prepare(argv, options))
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    std::unique_ptr<State> child(new (std::nothrow) State);
    if (!child)
    {
        return Fail(ErrorCode::kOutOfMemory, out_err);
    }
    child->captured[0] = options.capture_stdout;
    child->captured[1] = options.capture_stderr;
#if !defined(COMM_OS_LINUX)
    std::unique_lock<std::mutex> fork_lock(g_fork_mutex);
#endif
    int captures[4];
    for (int i = 0; i < 2; ++i)
    {
        Pipe& stream = child->streams[i];
        const int error = child->captured[i] ? stream.Open() : 0;
        if (error != 0)
        {
            return Fail(MapErrno(error), out_err);
        }
        captures[2 * i] = stream.read.value;
        captures[2 * i + 1] = stream.write.value;
    }
    Pipe errors;
    const int pipe_error = errors.Open();
    if (pipe_error != 0)
    {
        return Fail(MapErrno(pipe_error), out_err);
    }

    const char* dir = options.working_dir.c_str();
    const int error_read = errors.read.value;
    const int error_write = errors.write.value;
    const char* const* paths = args.paths.data();
    const size_t path_count = args.paths.size();
    char* const* argv_data = args.argv.data();
    char* const* envp = args.envp.data();
    const bool search_path = args.search_path;
    const pid_t pid = fork();
    if (pid < 0)
    {
        return Fail(MapErrno(errno), out_err);
    }
    if (pid == 0)
    {
        const int error = ExecChild(dir, captures, error_read, paths, path_count, argv_data, envp,
                                    search_path);
        ssize_t written;
        do
        {
            written = write(error_write, &error, sizeof(error));
        }
        while (written < 0 && errno == EINTR);
        _exit(127);
    }
#if !defined(COMM_OS_LINUX)
    fork_lock.unlock();
#endif

    child->pid = pid;
    errors.write.Close();
    child->streams[0].write.Close();
    child->streams[1].write.Close();
    int child_error = 0;
    const ssize_t count = Read(errors.read.value, &child_error, sizeof(child_error));
    if (count != 0)
    {
        if (count == static_cast<ssize_t>(sizeof(child_error)))
        {
            child->Reap(0);
            return Fail(MapErrno(child_error), out_err);
        }
        return Fail(count < 0 ? MapErrno(errno) : ErrorCode::kIoError, out_err);
    }
    state_.swap(child);
    return Succeed(out_err);
}

bool Process::ReadStdout(std::string& out_data, ErrorCode* out_err)
{
    return state_ ? ReadStream(state_->streams[0].read, state_->captured[0], out_data, out_err)
                  : Fail(ErrorCode::kInvalidArg, out_err);
}

bool Process::ReadStderr(std::string& out_data, ErrorCode* out_err)
{
    return state_ ? ReadStream(state_->streams[1].read, state_->captured[1], out_data, out_err)
                  : Fail(ErrorCode::kInvalidArg, out_err);
}

bool Process::Wait(int32& out_exit_code, ErrorCode* out_err)
{
    return state_ ? state_->WaitUntil(Clock::time_point::max(), out_exit_code, out_err)
                  : Fail(ErrorCode::kInvalidArg, out_err);
}

bool Process::WaitFor(uint32 timeout_ms, int32& out_exit_code, bool& out_exited, ErrorCode* out_err)
{
    const auto deadline = Clock::now() + Milliseconds(timeout_ms);
    out_exited = state_ ? state_->WaitUntil(deadline, out_exit_code, out_err)
                        : Fail(ErrorCode::kInvalidArg, out_err);
    return out_exited;
}

bool Process::WaitAndCapture(int32& out_exit_code, std::string* out_stdout, std::string* out_stderr,
                             int32 timeout_ms, ErrorCode* out_err)
{
    if (!state_ || timeout_ms < -1)
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    const auto deadline = timeout_ms < 0 ? Clock::time_point::max()
                                         : Clock::now() + Milliseconds(timeout_ms);
    std::string* outputs[] = {out_stdout, out_stderr};
    for (std::string* output : outputs)
    {
        if (output != nullptr)
        {
            output->clear();
        }
    }
    bool first = true;
    while (state_->streams[0].read.value >= 0 || state_->streams[1].read.value >= 0)
    {
        const int timeout = PollTimeout(deadline);
        if (!first && timeout == 0)
        {
            return Fail(ErrorCode::kTimedOut, out_err);
        }
        first = false;
        struct pollfd fds[] = {
            {state_->streams[0].read.value, POLLIN, 0},
            {state_->streams[1].read.value, POLLIN, 0}
        };
        const int ready = poll(fds, 2, timeout);
        if (ready == 0)
        {
            return Fail(ErrorCode::kTimedOut, out_err);
        }
        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return Fail(MapErrno(errno), out_err);
        }
        for (int i = 0; i < 2; ++i)
        {
            if (fds[i].revents != 0)
            {
                const ErrorCode error = DrainChunk(state_->streams[i].read, outputs[i]);
                if (error != ErrorCode::kOk)
                {
                    return Fail(error, out_err);
                }
            }
        }
    }
    return state_->WaitUntil(deadline, out_exit_code, out_err);
}

bool Process::Kill(ErrorCode* out_err)
{
    if (!IsRunning())
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    return kill(state_->pid, SIGKILL) == 0 ? Succeed(out_err) : Fail(MapErrno(errno), out_err);
}

bool Process::IsRunning() const
{
    return state_ && state_->Reap(WNOHANG) && state_->pid != 0;
}

uint64 Process::Pid() const
{
    return state_ ? static_cast<uint64>(state_->pid) : 0;
}
}
