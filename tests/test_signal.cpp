#include "comm_signal.h"
#include "test_framework.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error Signal must not expose Windows headers
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#if defined(COMM_OS_POSIX)
#include <signal.h>
#include <unistd.h>
#endif
#if defined(COMM_OS_LINUX)
#include <dirent.h>
#endif

using comm::ErrorCode;
using comm::Signal;

namespace
{
void Noop(int32, void*)
{
}

#if defined(COMM_OS_POSIX)
struct PreviousActions
{
    struct sigaction old_int = {};
    struct sigaction old_term = {};
    bool int_saved = false;
    bool term_saved = false;

    bool Ignore()
    {
        struct sigaction action = {};
        sigemptyset(&action.sa_mask);
        action.sa_handler = SIG_IGN;
        int_saved = sigaction(SIGINT, &action, &old_int) == 0;
        term_saved = sigaction(SIGTERM, &action, &old_term) == 0;
        return int_saved && term_saved;
    }

    ~PreviousActions()
    {
        Signal::UninstallShutdownHandler();
        if (int_saved)
        {
            sigaction(SIGINT, &old_int, nullptr);
        }
        if (term_saved)
        {
            sigaction(SIGTERM, &old_term, nullptr);
        }
    }
};

struct Observation
{
    std::mutex mutex;
    std::condition_variable changed;
    int32 signal = 0;
    bool self_uninstall = false;
    std::thread::id thread;

    static void Record(int32 signal_number, void* data)
    {
        Observation& observation = *static_cast<Observation*>(data);
        if (observation.self_uninstall)
        {
            Signal::UninstallShutdownHandler();
        }
        const std::lock_guard<std::mutex> lock(observation.mutex);
        observation.signal = signal_number;
        observation.thread = std::this_thread::get_id();
        observation.changed.notify_one();
    }

    bool Wait(std::unique_lock<std::mutex>& lock, int32 expected)
    {
        return changed.wait_for(lock, std::chrono::seconds(3), [this, expected]()
        {
            return signal == expected;
        });
    }
};
#endif

#if defined(COMM_OS_LINUX)
int OpenDescriptors()
{
    DIR* dir = opendir("/proc/self/fd");
    if (dir == nullptr)
    {
        return -1;
    }
    int count = 0;
    while (readdir(dir) != nullptr)
    {
        ++count;
    }
    closedir(dir);
    return count;
}
#endif
}

COMM_TEST(install_uninstall_and_reset)
{
    ErrorCode error;
    COMM_EXPECT_TRUE(Signal::IgnoreSigPipe(&error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
#if defined(COMM_OS_POSIX)
    struct sigaction action = {};
    COMM_ASSERT_EQ(sigaction(SIGPIPE, nullptr, &action), 0);
    COMM_EXPECT_EQ(action.sa_handler, SIG_IGN);
#endif
    Signal::UninstallShutdownHandler();
    Signal::ResetShutdownFlag();
    COMM_EXPECT_FALSE(Signal::ShutdownRequested());
    COMM_EXPECT_EQ(Signal::LastShutdownSignal(), 0);
    COMM_EXPECT_FALSE(Signal::InstallShutdownHandler(nullptr, nullptr, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_ASSERT_TRUE(Signal::InstallShutdownHandler(Noop));
    COMM_EXPECT_FALSE(Signal::InstallShutdownHandler(Noop, nullptr, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kBusy);
    Signal::UninstallShutdownHandler();
    Signal::UninstallShutdownHandler();
    COMM_EXPECT_TRUE(Signal::InstallShutdownHandler(Noop));
    Signal::UninstallShutdownHandler();
}

#if defined(COMM_OS_POSIX)
COMM_TEST(real_signals_and_restoration)
{
    Observation observation;
    PreviousActions previous;
    COMM_ASSERT_TRUE(previous.Ignore());
    COMM_ASSERT_TRUE(Signal::InstallShutdownHandler(Observation::Record, &observation));
    {
        std::unique_lock<std::mutex> lock(observation.mutex);
        COMM_ASSERT_EQ(raise(SIGTERM), 0);
        COMM_ASSERT_TRUE(observation.Wait(lock, SIGTERM));
        COMM_EXPECT_NE(observation.thread, std::this_thread::get_id());
        COMM_EXPECT_TRUE(Signal::ShutdownRequested());
        COMM_EXPECT_EQ(Signal::LastShutdownSignal(), SIGTERM);
        COMM_ASSERT_EQ(kill(getpid(), SIGINT), 0);
        COMM_ASSERT_TRUE(observation.Wait(lock, SIGINT));
        COMM_EXPECT_EQ(Signal::LastShutdownSignal(), SIGINT);
    }
    Signal::UninstallShutdownHandler();
    Signal::ResetShutdownFlag();
    COMM_EXPECT_EQ(raise(SIGTERM), 0);
    COMM_EXPECT_EQ(raise(SIGINT), 0);
    COMM_EXPECT_FALSE(Signal::ShutdownRequested());
    COMM_EXPECT_EQ(Signal::LastShutdownSignal(), 0);
}

COMM_TEST(callback_can_uninstall)
{
    Observation observation;
    observation.self_uninstall = true;
    PreviousActions previous;
    COMM_ASSERT_TRUE(previous.Ignore());
    COMM_ASSERT_TRUE(Signal::InstallShutdownHandler(Observation::Record, &observation));
    {
        std::unique_lock<std::mutex> lock(observation.mutex);
        COMM_ASSERT_EQ(raise(SIGTERM), 0);
        COMM_ASSERT_TRUE(observation.Wait(lock, SIGTERM));
    }
    Signal::UninstallShutdownHandler();
    COMM_EXPECT_TRUE(Signal::InstallShutdownHandler(Noop));
    Signal::UninstallShutdownHandler();
}

COMM_TEST(concurrent_delivery_and_uninstall)
{
    PreviousActions previous;
    COMM_ASSERT_TRUE(previous.Ignore());
#if defined(COMM_OS_LINUX)
    const int before = OpenDescriptors();
    COMM_ASSERT_TRUE(before >= 0);
#endif
    std::atomic<bool> stop(false);
    std::thread sender([&stop]()
    {
        while (!stop.load())
        {
            kill(getpid(), SIGTERM);
            kill(getpid(), SIGINT);
            std::this_thread::yield();
        }
    });
    for (int i = 0; i < 50; ++i)
    {
        COMM_EXPECT_TRUE(Signal::InstallShutdownHandler(Noop));
        Signal::UninstallShutdownHandler();
    }
    stop.store(true);
    sender.join();
#if defined(COMM_OS_LINUX)
    COMM_EXPECT_EQ(OpenDescriptors(), before);
#endif
    Signal::ResetShutdownFlag();
}
#endif

int main()
{
    return COMM_RUN_ALL_TESTS();
}
