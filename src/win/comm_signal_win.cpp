#include "comm_signal.h"
#include "win/win_utf8.h"

#include <atomic>
#include <condition_variable>
#include <csignal>
#include <mutex>

namespace comm
{
namespace
{
static_assert(ATOMIC_INT_LOCK_FREE == 2, "Shutdown status must be lock-free");

// Zero encodes "not requested"; the flag and last signal share one state.
std::atomic<int> g_last_signal(0);
thread_local bool g_in_callback = false;

struct HandlerState
{
    std::mutex mutex;
    std::condition_variable changed;
    ShutdownCallback callback = nullptr;
    void* user_data = nullptr;
    size_t in_flight = 0;
    bool stopping = false;
    bool removed = false;
    uint64 completed = 0;

    ~HandlerState()
    {
        Signal::UninstallShutdownHandler();
    }

    void FinishIfDrained()
    {
        if (stopping && removed && in_flight == 0)
        {
            stopping = false;
            removed = false;
            ++completed;
            changed.notify_all();
        }
    }
};

HandlerState& State()
{
    static HandlerState state;
    return state;
}

BOOL WINAPI OnControl(DWORD event)
{
    int32 signal_number;
    switch (event)
    {
        case CTRL_C_EVENT: signal_number = SIGINT; break;
        case CTRL_BREAK_EVENT: signal_number = SIGBREAK; break;
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT: signal_number = SIGTERM; break;
        default: return FALSE;
    }

    HandlerState& state = State();
    std::unique_lock<std::mutex> lock(state.mutex);
    if (state.callback == nullptr)
    {
        return FALSE;
    }
    const ShutdownCallback callback = state.callback;
    void* const user_data = state.user_data;
    ++state.in_flight;
    g_last_signal.store(signal_number, std::memory_order_relaxed);
    lock.unlock();

    g_in_callback = true;
    callback(signal_number, user_data);
    g_in_callback = false;

    lock.lock();
    --state.in_flight;
    state.FinishIfDrained();
    return TRUE;
}
}

bool Signal::IgnoreSigPipe(ErrorCode* out_err)
{
    SetError(out_err, ErrorCode::kOk);
    return true;
}

bool Signal::InstallShutdownHandler(ShutdownCallback callback, void* user_data, ErrorCode* out_err)
{
    if (callback == nullptr)
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return false;
    }
    HandlerState& state = State();
    const std::lock_guard<std::mutex> lock(state.mutex);
    if (state.callback != nullptr || state.stopping)
    {
        SetError(out_err, ErrorCode::kBusy);
        return false;
    }
    if (!SetConsoleCtrlHandler(OnControl, TRUE))
    {
        SetError(out_err, LastSystemError());
        return false;
    }
    state.callback = callback;
    state.user_data = user_data;
    SetError(out_err, ErrorCode::kOk);
    return true;
}

void Signal::UninstallShutdownHandler()
{
    HandlerState& state = State();
    std::unique_lock<std::mutex> lock(state.mutex);
    const uint64 completed = state.completed;
    if (state.callback != nullptr)
    {
        state.callback = nullptr;
        state.user_data = nullptr;
        state.stopping = true;
        lock.unlock();
        SetConsoleCtrlHandler(OnControl, FALSE);
        lock.lock();
        state.removed = true;
        state.FinishIfDrained();
    }
    if (!g_in_callback && state.stopping)
    {
        state.changed.wait(lock, [&state, completed]()
        {
            return state.completed != completed;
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
