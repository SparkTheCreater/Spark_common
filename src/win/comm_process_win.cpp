#include "comm_process.h"
#include "win/win_utf8.h"

#include <chrono>
#include <map>
#include <new>
#include <thread>

namespace comm
{
namespace
{
using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;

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

struct Handle
{
    HANDLE value = nullptr;

    ~Handle()
    {
        Close();
    }

    void Close()
    {
        if (value != nullptr && value != INVALID_HANDLE_VALUE)
        {
            CloseHandle(value);
        }
        value = nullptr;
    }
};

struct Pipe
{
    Handle read;
    Handle write;

    bool Open(SECURITY_ATTRIBUTES& security)
    {
        return CreatePipe(&read.value, &write.value, &security, 0) != FALSE &&
               SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0) != FALSE;
    }
};

struct InheritedHandles
{
    std::vector<unsigned char> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;

    ~InheritedHandles()
    {
        if (list != nullptr)
        {
            DeleteProcThreadAttributeList(list);
        }
    }

    bool Open(HANDLE (&handles)[3])
    {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        if (bytes == 0)
        {
            return false;
        }
        storage.resize(bytes);
        const auto candidate = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(candidate, 1, 0, &bytes))
        {
            return false;
        }
        list = candidate;
        return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         handles, sizeof(handles), nullptr, nullptr) != FALSE;
    }
};

bool DuplicateStdHandle(DWORD id, SECURITY_ATTRIBUTES& security, Handle& out_handle)
{
    const HANDLE source = GetStdHandle(id);
    if (source == nullptr || source == INVALID_HANDLE_VALUE)
    {
        const DWORD access = id == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE;
        out_handle.value = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return out_handle.value != INVALID_HANDLE_VALUE;
    }
    const HANDLE self = GetCurrentProcess();
    return DuplicateHandle(self, source, self, &out_handle.value, 0, TRUE,
                           DUPLICATE_SAME_ACCESS) != FALSE;
}

bool ToWide(const std::string& value, std::wstring& out_value, ErrorCode* out_err)
{
    if (value.find('\0') != std::string::npos)
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    return win_detail::Utf8ToWide(value, out_value, out_err);
}

void AppendArgument(std::wstring& line, const std::wstring& argument)
{
    // Inside quotes, double the backslashes that precede a quote or the end.
    line += L'"';
    size_t slashes = 0;
    for (wchar_t ch : argument)
    {
        if (ch == L'\\')
        {
            ++slashes;
            continue;
        }
        line.append(slashes, L'\\');
        if (ch == L'"')
        {
            line.append(slashes + 1, L'\\');
        }
        line += ch;
        slashes = 0;
    }
    line.append(slashes, L'\\');
    line.append(slashes, L'\\');
    line += L'"';
}

bool BuildCommandLine(const std::vector<std::string>& argv, std::wstring& line, ErrorCode* out_err)
{
    std::wstring argument;
    if (!ToWide(argv.front(), argument, out_err))
    {
        return false;
    }
    if (argument.find(L'"') != std::wstring::npos)
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    // The CRT parses argv[0] as a program name, with no backslash escapes.
    line = L'"' + argument + L'"';
    for (size_t i = 1; i < argv.size(); ++i)
    {
        if (!ToWide(argv[i], argument, out_err))
        {
            return false;
        }
        line += L' ';
        AppendArgument(line, argument);
    }
    return true;
}

struct EnvLess
{
    bool operator()(const std::wstring& lhs, const std::wstring& rhs) const
    {
        return CompareStringOrdinal(lhs.c_str(), -1, rhs.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

bool BuildEnvironment(const ProcessOptions& options, std::vector<wchar_t>& block,
                      ErrorCode* out_err)
{
    std::map<std::wstring, std::wstring, EnvLess> env;
    if (!options.clear_env)
    {
        struct Environment
        {
            wchar_t* data = GetEnvironmentStringsW();

            ~Environment()
            {
                if (data != nullptr)
                {
                    FreeEnvironmentStringsW(data);
                }
            }
        } inherited;
        if (inherited.data == nullptr)
        {
            return Fail(LastSystemError(), out_err);
        }
        for (const wchar_t* current = inherited.data; *current != L'\0';)
        {
            const std::wstring entry(current);
            current += entry.size() + 1;
            // Inherited per-drive current-directory keys start with '='.
            const size_t split = entry.find(L'=', 1);
            if (split != std::wstring::npos)
            {
                env.emplace(entry.substr(0, split), entry.substr(split + 1));
            }
        }
    }
    for (const auto& entry : options.env_overrides)
    {
        if (entry.first.empty() || entry.first.find('=') != std::string::npos)
        {
            return Fail(ErrorCode::kInvalidArg, out_err);
        }
        std::wstring key;
        std::wstring value;
        if (!ToWide(entry.first, key, out_err) || !ToWide(entry.second, value, out_err))
        {
            return false;
        }
        env[std::move(key)] = std::move(value);
    }
    for (const auto& entry : env)
    {
        block.insert(block.end(), entry.first.begin(), entry.first.end());
        block.push_back(L'=');
        block.insert(block.end(), entry.second.begin(), entry.second.end());
        block.push_back(L'\0');
    }
    if (block.empty())
    {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return true;
}

ErrorCode PipeFailure(Handle& handle)
{
    const DWORD error = GetLastError();
    if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED)
    {
        handle.Close();
        return ErrorCode::kOk;
    }
    return MapSystemError(static_cast<int32>(error));
}

ErrorCode DrainChunk(Handle& handle, std::string* output, bool blocking, bool& progress)
{
    char buffer[8192];
    DWORD available = static_cast<DWORD>(sizeof(buffer));
    if (!blocking && !PeekNamedPipe(handle.value, nullptr, 0, nullptr, &available, nullptr))
    {
        return PipeFailure(handle);
    }
    if (available == 0)
    {
        return ErrorCode::kOk;
    }
    const DWORD limit = static_cast<DWORD>(sizeof(buffer));
    DWORD count = 0;
    if (!ReadFile(handle.value, buffer, available < limit ? available : limit, &count, nullptr))
    {
        return PipeFailure(handle);
    }
    if (count == 0)
    {
        handle.Close();
    }
    else
    {
        progress = true;
        if (output != nullptr)
        {
            output->append(buffer, count);
        }
    }
    return ErrorCode::kOk;
}

bool ReadStream(Handle& handle, bool captured, std::string& output, ErrorCode* out_err)
{
    if (!captured)
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    output.clear();
    while (handle.value != nullptr)
    {
        bool progress = false;
        const ErrorCode error = DrainChunk(handle, &output, true, progress);
        if (error != ErrorCode::kOk)
        {
            return Fail(error, out_err);
        }
    }
    return Succeed(out_err);
}

DWORD WaitTimeout(Clock::time_point deadline)
{
    if (deadline == Clock::time_point::max())
    {
        return INFINITE;
    }
    const auto remaining = deadline - Clock::now();
    if (remaining <= Clock::duration::zero())
    {
        return 0;
    }
    const auto ms = std::chrono::duration_cast<Milliseconds>(remaining).count();
    return ms >= static_cast<int64>(INFINITE - 1) ? INFINITE - 1 : static_cast<DWORD>(ms) + 1;
}
}

struct Process::State
{
    Pipe streams[2];
    bool captured[2] = {};
    Handle process;
    DWORD pid = 0;
    int32 exit_code = 0;

    ~State()
    {
        streams[0].read.Close();
        streams[1].read.Close();
        if (process.value != nullptr && WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT)
        {
            TerminateProcess(process.value, 1);
            WaitForSingleObject(process.value, INFINITE);
        }
    }

    bool WaitUntil(Clock::time_point deadline, int32& out_exit_code, ErrorCode* out_err)
    {
        while (process.value != nullptr)
        {
            const DWORD result = WaitForSingleObject(process.value, WaitTimeout(deadline));
            if (result == WAIT_TIMEOUT)
            {
                if (Clock::now() >= deadline)
                {
                    return Fail(ErrorCode::kTimedOut, out_err);
                }
                continue;
            }
            DWORD status;
            if (result != WAIT_OBJECT_0 || !GetExitCodeProcess(process.value, &status))
            {
                return Fail(LastSystemError(), out_err);
            }
            exit_code = static_cast<int32>(status);
            process.Close();
            pid = 0;
        }
        out_exit_code = exit_code;
        return Succeed(out_err);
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

    std::wstring command;
    std::wstring directory;
    std::vector<wchar_t> environment;
    if (!BuildCommandLine(argv, command, out_err) || !ToWide(options.working_dir, directory, out_err) ||
        !BuildEnvironment(options, environment, out_err))
    {
        return false;
    }
    std::unique_ptr<State> child(new (std::nothrow) State);
    if (!child)
    {
        return Fail(ErrorCode::kOutOfMemory, out_err);
    }
    child->captured[0] = options.capture_stdout;
    child->captured[1] = options.capture_stderr;
    SECURITY_ATTRIBUTES security = {static_cast<DWORD>(sizeof(security)), nullptr, TRUE};
    Handle inherited[3];
    HANDLE handles[3];
    const DWORD std_ids[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    for (int i = 0; i < 3; ++i)
    {
        if (i > 0 && child->captured[i - 1])
        {
            Pipe& stream = child->streams[i - 1];
            if (!stream.Open(security))
            {
                return Fail(LastSystemError(), out_err);
            }
            handles[i] = stream.write.value;
        }
        else
        {
            if (!DuplicateStdHandle(std_ids[i], security, inherited[i]))
            {
                return Fail(LastSystemError(), out_err);
            }
            handles[i] = inherited[i].value;
        }
    }
    InheritedHandles attributes;
    if (!attributes.Open(handles))
    {
        return Fail(LastSystemError(), out_err);
    }

    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = static_cast<DWORD>(sizeof(startup));
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = handles[0];
    startup.StartupInfo.hStdOutput = handles[1];
    startup.StartupInfo.hStdError = handles[2];
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, TRUE,
                        CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, environment.data(),
                        directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &process))
    {
        return Fail(LastSystemError(), out_err);
    }
    CloseHandle(process.hThread);
    child->process.value = process.hProcess;
    child->pid = process.dwProcessId;
    child->streams[0].write.Close();
    child->streams[1].write.Close();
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
    while (true)
    {
        bool progress = false;
        bool pipes_open = false;
        for (int i = 0; i < 2; ++i)
        {
            Handle& pipe = state_->streams[i].read;
            if (pipe.value != nullptr)
            {
                const ErrorCode error = DrainChunk(pipe, outputs[i], false, progress);
                if (error != ErrorCode::kOk)
                {
                    return Fail(error, out_err);
                }
                pipes_open = pipes_open || pipe.value != nullptr;
            }
        }
        if (!pipes_open)
        {
            return state_->WaitUntil(deadline, out_exit_code, out_err);
        }
        const auto now = Clock::now();
        if (now >= deadline)
        {
            return Fail(ErrorCode::kTimedOut, out_err);
        }
        if (!progress)
        {
            const auto next = now + Milliseconds(2);
            std::this_thread::sleep_until(next < deadline ? next : deadline);
        }
    }
}

bool Process::Kill(ErrorCode* out_err)
{
    if (!IsRunning())
    {
        return Fail(ErrorCode::kInvalidArg, out_err);
    }
    if (TerminateProcess(state_->process.value, 1))
    {
        return Succeed(out_err);
    }
    const ErrorCode error = LastSystemError();
    return IsRunning() ? Fail(error, out_err) : Succeed(out_err);
}

bool Process::IsRunning() const
{
    int32 ignored;
    return state_ && !state_->WaitUntil(Clock::now(), ignored, nullptr) &&
           state_->process.value != nullptr;
}

uint64 Process::Pid() const
{
    return state_ ? state_->pid : 0;
}
}
