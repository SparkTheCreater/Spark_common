#include "common.h"
#include "test_framework.h"

namespace
{
struct FlagLock
{
    void lock()
    {
        locked = true;
    }

    void unlock()
    {
        locked = false;
    }

    bool locked = false;
};

struct ThreadState
{
    uint32 key;
    bool valid_self;
    bool isolated_tls;
};

void* CALLBACK RunThread(void* data)
{
    ThreadState& state = *static_cast<ThreadState*>(data);
    state.valid_self = Thread::GetSelfId() != COMM_INVALID_THREAD;
    state.isolated_tls = ThreadTls::GetValue(state.key) == nullptr &&
        ThreadTls::SetValue(state.key, data) == RET_OK &&
        ThreadTls::GetValue(state.key) == data;
    return nullptr;
}
}

COMM_TEST(lock_guards)
{
    std::mutex mutex;
    {
        LockGuard guard(mutex);
    }
    COMM_ASSERT_TRUE(mutex.try_lock());
    mutex.unlock();

    FlagLock flag;
    {
        ScopeGuard<FlagLock> guard(flag);
        COMM_EXPECT_TRUE(flag.locked);
    }
    COMM_EXPECT_FALSE(flag.locked);
}

#if defined(COMM_OS_LINUX) || defined(COMM_OS_ANDROID)
COMM_TEST(semaphore_wait_and_post)
{
    Semaphore sem(1);
    COMM_EXPECT_TRUE(sem.Wait(20));
    COMM_EXPECT_FALSE(sem.Wait(0));
    COMM_ASSERT_TRUE(sem.Post());
    COMM_EXPECT_TRUE(sem.Wait(20));
}
#endif

COMM_TEST(time_functions)
{
    COMM_EXPECT_GT(Time::TimeNow(), 0);
    const uint32 start = Time::GetTimeTick();
    Time::SleepMs(25);
    COMM_EXPECT_GT(static_cast<uint32>(Time::GetTimeTick() - start), 0U);
}

COMM_TEST(thread_and_tls)
{
    COMM_EXPECT_NE(Thread::GetSelfId(), COMM_INVALID_THREAD);
    static ThreadState state = {};
    state.key = ThreadTls::Create();
    COMM_ASSERT_TRUE(state.key != COMM_INVALID_TLS);

    COMM_EXPECT_EQ(ThreadTls::SetValue(state.key, &state), RET_OK);
    const COMM_THREAD_HANDLE thread = Thread::Create(&RunThread, &state);
    COMM_EXPECT_NE(thread, COMM_INVALID_THREAD);
    if (thread != COMM_INVALID_THREAD)
    {
        COMM_ASSERT_EQ(Thread::Wait(thread), RET_OK);
        COMM_EXPECT_TRUE(state.valid_self);
        COMM_EXPECT_TRUE(state.isolated_tls);
    }
    COMM_EXPECT_EQ(ThreadTls::GetValue(state.key), &state);
    COMM_EXPECT_EQ(ThreadTls::Destroy(state.key), RET_OK);
}

COMM_TEST(socket_address_select_and_byte_order)
{
    COMM_ASSERT_EQ(Socket::Init(), RET_OK);

    COMM_ADDR_T address = {};
    const uint16 port = 43210;
    COMM_EXPECT_EQ(CommAddr::MakeAddrByString(COMM_AF_INET, "127.0.0.1", port, &address), RET_OK);
    COMM_EXPECT_EQ(CommAddr::GetAddrPort(&address), port);
    COMM_EXPECT_STREQ(CommAddr::GetAddrString(&address), "127.0.0.1");
#if defined(OS_SUPPORT_IPV6)
    COMM_EXPECT_EQ(CommAddr::MakeAddrByString(COMM_AF_INET6, "::1", port, &address), RET_OK);
    COMM_EXPECT_EQ(CommAddr::GetAddrPort(&address), port);
    COMM_EXPECT_STREQ(CommAddr::GetAddrString(&address), "::1");
#endif
    COMM_EXPECT_EQ(COMM_Htons(port), htons(port));
    COMM_EXPECT_EQ(COMM_Ntohs(COMM_Htons(port)), port);
    const uint32 ipv4 = 0x7F000001U;
    COMM_EXPECT_EQ(COMM_Htonl(ipv4), htonl(ipv4));
    COMM_EXPECT_EQ(COMM_Ntohl(COMM_Htonl(ipv4)), ipv4);

    const int32 socket = Socket::Create(COMM_AF_INET, SOCK_STREAM, IPPROTO_TCP);
    COMM_EXPECT_NE(socket, static_cast<int32>(RET_ERROR));
    if (socket != RET_ERROR)
    {
        fd_set readable;
        FD_ZERO(&readable);
#if defined(COMM_OS_POSIX)
        const bool can_select = socket >= 0 && socket < FD_SETSIZE;
        COMM_EXPECT_TRUE(can_select);
        if (can_select)
#endif
        {
            COMM_EXPECT_EQ(Select::IsSet(socket, &readable), 0);
            FD_SET(static_cast<COMM_SOCK_T>(socket), &readable);
            COMM_EXPECT_NE(Select::IsSet(socket, &readable), 0);
        }
        COMM_EXPECT_EQ(Socket::Close(socket), RET_OK);
    }
    COMM_EXPECT_EQ(Socket::Cleanup(), RET_OK);
}

COMM_TEST(cpu_usage)
{
    double percent = -1.0;
    const bool sampled = comm::GetCpuUsagePercent(percent);
#if !defined(COMM_OS_MACOS)
    COMM_ASSERT_TRUE(sampled);
#endif
    if (sampled)
    {
        COMM_EXPECT_GE(percent, 0.0);
        COMM_EXPECT_LE(percent, 100.0);
    }
}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
