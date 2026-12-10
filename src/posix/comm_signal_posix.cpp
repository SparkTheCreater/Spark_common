#include "comm_signal.h"

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace comm
{
namespace
{
static_assert(ATOMIC_INT_LOCK_FREE == 2, "Signal handlers need lock-free integer atomics");

// The high bit closes admission; the remaining bits count handlers in flight.
// Closing admission and draining those handlers prevents writes to a reused fd.
constexpr unsigned kDisabled = ~0U ^ (~0U >> 1);
std::atomic<unsigned> g_gate(kDisabled);
std::atomic<int> g_write_fd(-1);
// Zero encodes "not requested", so reset and signal delivery cannot leave
// separate status and signal atomics in disagreement.
std::atomic<int> g_last_signal(0);
std::atomic<bool> g_stopping(false);
thread_local bool g_dispatch_thread = false;

enum class Phase
{
    kIdle,
    kActive,
    kJoining,
    kDetached
};

struct Dispatcher
{
    std::mutex mutex;
    std::condition_variable changed;
    Phase phase = Phase::kIdle;
    uint64 completed = 0;
    pthread_t thread = {};
    int pipe[2] = {-1, -1};
    struct sigaction old_int = {};
    struct sigaction old_term = {};
    ShutdownCallback callback = nullptr;
    void* user_data = nullptr;

    ~Dispatcher()
    {
        Signal::UninstallShutdownHandler();
    }

    void ClosePipe()
    {
        for (int& fd : pipe)
        {
            if (fd >= 0)
            {
                close(fd);
                fd = -1;
            }
        }
    }

    int OpenPipe()
    {
#if defined(COMM_OS_LINUX)
        if (pipe2(pipe, O_CLOEXEC | O_NONBLOCK) < 0)
        {
            return errno;
        }
#else
        if (::pipe(pipe) < 0)
        {
            return errno;
        }
        for (int fd : pipe)
        {
            if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
            {
                const int error = errno;
                ClosePipe();
                return error;
            }
        }
#endif
        return 0;
    }

    void Finish()
    {
        ClosePipe();
        callback = nullptr;
        user_data = nullptr;
        phase = Phase::kIdle;
        ++completed;
        changed.notify_all();
    }
};

Dispatcher& State()
{
    static Dispatcher dispatcher;
    return dispatcher;
}

void Wake(int fd, unsigned char message)
{
    ssize_t result;
    do
    {
        result = write(fd, &message, 1);
    }
    while (result < 0 && errno == EINTR);
    // A full pipe already has a wakeup pending.
}

void OnSignal(int signal_number)
{
    const int saved_errno = errno;
    if ((g_gate.fetch_add(1, std::memory_order_acq_rel) & kDisabled) == 0)
    {
        g_last_signal.store(signal_number, std::memory_order_relaxed);
        Wake(g_write_fd.load(std::memory_order_relaxed), static_cast<unsigned char>(signal_number));
    }
    g_gate.fetch_sub(1, std::memory_order_release);
    errno = saved_errno;
}

void* Dispatch(void* opaque)
{
    Dispatcher& dispatcher = *static_cast<Dispatcher*>(opaque);
    g_dispatch_thread = true;
    while (!g_stopping.load(std::memory_order_acquire))
    {
        struct pollfd read_end = {dispatcher.pipe[0], POLLIN, 0};
        const int ready = poll(&read_end, 1, -1);
        if (ready > 0)
        {
            unsigned char messages[128];
            const ssize_t count = read(read_end.fd, messages, sizeof(messages));
            for (ssize_t i = 0; i < count && !g_stopping.load(std::memory_order_acquire); ++i)
            {
                dispatcher.callback(messages[i], dispatcher.user_data);
            }
        }
    }
    std::lock_guard<std::mutex> lock(dispatcher.mutex);
    if (dispatcher.phase == Phase::kDetached)
    {
        dispatcher.Finish();
    }
    return nullptr;
}

void Stop(Dispatcher& dispatcher, std::unique_lock<std::mutex>& lock)
{
    g_gate.fetch_or(kDisabled, std::memory_order_acq_rel);
    while (g_gate.load(std::memory_order_acquire) != kDisabled)
    {
        std::this_thread::yield();
    }
    g_write_fd.store(-1, std::memory_order_relaxed);
    g_stopping.store(true, std::memory_order_release);
    Wake(dispatcher.pipe[1], 0);

    if (g_dispatch_thread)
    {
        dispatcher.phase = Phase::kDetached;
        pthread_detach(dispatcher.thread);
        return;
    }
    dispatcher.phase = Phase::kJoining;
    lock.unlock();
    pthread_join(dispatcher.thread, nullptr);
    lock.lock();
    dispatcher.Finish();
}
}

bool Signal::IgnoreSigPipe(ErrorCode* out_err)
{
    struct sigaction action = {};
    sigemptyset(&action.sa_mask);
    action.sa_handler = SIG_IGN;
    const bool success = sigaction(SIGPIPE, &action, nullptr) == 0;
    SetError(out_err, success ? ErrorCode::kOk : MapErrno(errno));
    return success;
}

bool Signal::InstallShutdownHandler(ShutdownCallback callback, void* user_data, ErrorCode* out_err)
{
    if (callback == nullptr)
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return false;
    }
    Dispatcher& dispatcher = State();
    std::unique_lock<std::mutex> lock(dispatcher.mutex);
    if (dispatcher.phase != Phase::kIdle)
    {
        SetError(out_err, ErrorCode::kBusy);
        return false;
    }
    const int pipe_error = dispatcher.OpenPipe();
    if (pipe_error != 0)
    {
        SetError(out_err, MapErrno(pipe_error));
        return false;
    }

    dispatcher.callback = callback;
    dispatcher.user_data = user_data;
    g_stopping.store(false, std::memory_order_relaxed);
    const int thread_error = pthread_create(&dispatcher.thread, nullptr, Dispatch, &dispatcher);
    if (thread_error != 0)
    {
        dispatcher.Finish();
        SetError(out_err, MapErrno(thread_error));
        return false;
    }
    struct sigaction action = {};
    sigemptyset(&action.sa_mask);
    action.sa_handler = OnSignal;
    action.sa_flags = SA_RESTART;
    int signal_error = 0;
    if (sigaction(SIGINT, &action, &dispatcher.old_int) != 0)
    {
        signal_error = errno;
    }
    else if (sigaction(SIGTERM, &action, &dispatcher.old_term) != 0)
    {
        signal_error = errno;
        sigaction(SIGINT, &dispatcher.old_int, nullptr);
    }
    if (signal_error != 0)
    {
        Stop(dispatcher, lock);
        SetError(out_err, MapErrno(signal_error));
        return false;
    }

    g_write_fd.store(dispatcher.pipe[1], std::memory_order_relaxed);
    g_gate.fetch_and(~kDisabled, std::memory_order_release);
    dispatcher.phase = Phase::kActive;
    SetError(out_err, ErrorCode::kOk);
    return true;
}

void Signal::UninstallShutdownHandler()
{
    Dispatcher& dispatcher = State();
    std::unique_lock<std::mutex> lock(dispatcher.mutex);
    if (dispatcher.phase == Phase::kActive)
    {
        sigaction(SIGINT, &dispatcher.old_int, nullptr);
        sigaction(SIGTERM, &dispatcher.old_term, nullptr);
        Stop(dispatcher, lock);
    }
    else if (dispatcher.phase != Phase::kIdle && !g_dispatch_thread)
    {
        // Only wait for the registration observed here, even if another thread
        // installs a replacement before this caller wakes.
        const uint64 completed = dispatcher.completed;
        dispatcher.changed.wait(lock, [&dispatcher, completed]()
        {
            return dispatcher.completed != completed;
        });
    }
}

bool Signal::ShutdownRequested()
{
    return LastShutdownSignal() != 0;
}

int32 Signal::LastShutdownSignal()
{
    return g_last_signal.load(std::memory_order_relaxed);
}

void Signal::ResetShutdownFlag()
{
    g_last_signal.store(0, std::memory_order_relaxed);
}
}
