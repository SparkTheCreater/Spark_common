#include "comm_addr.h"
#include "comm_select.h"
#include "test_framework.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>
#if defined(COMM_OS_POSIX)
#include <pthread.h>
#include <signal.h>
#endif

namespace
{
COMM_TEST(address_conversion_and_bounds)
{
    COMM_ADDR_T address = {};
    COMM_ASSERT_EQ(CommAddr::MakeAddrByString(AF_INET, "127.0.0.1", 8080, &address), RET_OK);
    COMM_EXPECT_EQ(CommAddr::GetAddrPort(&address), 8080);
    COMM_EXPECT_EQ(CommAddr::ToString(&address), "127.0.0.1");
    COMM_EXPECT_EQ(CommAddr::ToString(nullptr), "");
    char text[64];
    COMM_EXPECT_STREQ(CommAddr::GetAddrString(&address, text, sizeof(text)), "127.0.0.1");
    COMM_EXPECT_EQ(CommAddr::GetAddrString(&address, text, 1), nullptr);
    COMM_EXPECT_EQ(CommAddr::GetAddrString(&address, text, 0), nullptr);
    COMM_EXPECT_EQ(CommAddr::GetAddrString(&address, nullptr, sizeof(text)), nullptr);

    sockaddr unknown = {};
    unknown.sa_family = AF_UNSPEC;
    COMM_EXPECT_EQ(CommAddr::MakeAddr(&unknown, sizeof(unknown), &address), RET_ERROR);
    COMM_EXPECT_EQ(CommAddr::MakeAddr(&unknown, 0, &address), RET_ERROR);
    unsigned char short_address = 0;
    COMM_EXPECT_EQ(CommAddr::MakeAddr(&short_address, 1, &address), RET_ERROR);

    in_addr binary = {};
    COMM_EXPECT_EQ(CommAddr::InetPton(AF_INET, "127.0.0.1", &binary, sizeof(binary) - 1), RET_ERROR);
    COMM_EXPECT_EQ(binary.s_addr, 0u);
    COMM_ASSERT_EQ(CommAddr::InetPton(AF_INET, "127.0.0.1", &binary, sizeof(binary)), RET_OK);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&binary);
    COMM_EXPECT_EQ(CommAddr::InetNtop(AF_INET, bytes, text, 0), nullptr);
    COMM_EXPECT_EQ(CommAddr::InetNtop(AF_INET, nullptr, text, sizeof(text)), nullptr);
    COMM_EXPECT_STREQ(CommAddr::InetNtop(AF_INET, bytes, text, sizeof(text)), "127.0.0.1");
    COMM_EXPECT_EQ(CommAddr::InetPton(nullptr, &binary), RET_ERROR);

#if defined(OS_SUPPORT_IPV6)
    COMM_ASSERT_EQ(CommAddr::MakeAddrByString(AF_INET6, "::1", 8081, &address), RET_OK);
    COMM_EXPECT_EQ(CommAddr::GetAddrPort(&address), 8081);
    COMM_EXPECT_EQ(CommAddr::ToString(&address), "::1");
    COMM_EXPECT_EQ(CommAddr::InetPton(AF_INET6, "::1", &binary, sizeof(binary)), RET_ERROR);
    in6_addr binary6 = {};
    COMM_EXPECT_EQ(CommAddr::InetPton(AF_INET6, "::1", &binary6, sizeof(binary6)), RET_OK);
#endif
}

COMM_TEST(address_strings_are_thread_local)
{
    const int count = 8;
    std::atomic<int> ready(0);
    std::atomic<bool> valid(true);
    std::vector<std::thread> threads;
    for (int i = 0; i < count; ++i)
    {
        threads.emplace_back([i, &ready, &valid]
        {
            const std::string ip = "127.0.0." + std::to_string(i + 1);
            COMM_ADDR_T address = {};
            if (CommAddr::MakeAddrByString(AF_INET, ip.c_str(), 0, &address) != RET_OK)
            {
                valid.store(false);
            }
            const char* text = CommAddr::GetAddrString(&address);
            ready.fetch_add(1);
            while (ready.load() != count)
            {
                std::this_thread::yield();
            }
            for (int attempt = 0; attempt < 10000; ++attempt)
            {
                if (!text || ip != text)
                {
                    valid.store(false);
                    return;
                }
                text = CommAddr::GetAddrString(&address);
            }
        });
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }
    COMM_EXPECT_TRUE(valid.load());
}

#if defined(COMM_OS_POSIX)
void InterruptSelect(int)
{
}

COMM_TEST(select_uses_one_timeout_across_interruptions)
{
    struct sigaction action = {};
    struct sigaction original = {};
    action.sa_handler = InterruptSelect;
    COMM_ASSERT_EQ(sigemptyset(&action.sa_mask), 0);
    COMM_ASSERT_EQ(sigaction(SIGUSR1, &action, &original), 0);
    const pthread_t target = pthread_self();
    std::atomic<bool> done(false);
    std::thread interrupter([target, &done]
    {
        for (int i = 0; i < 50 && !done.load(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            pthread_kill(target, SIGUSR1);
        }
    });
    timeval timeout = {0, 30000};
    const auto start = std::chrono::steady_clock::now();
    const int32 result = Select::SelectEx(0, nullptr, nullptr, nullptr, &timeout);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    done.store(true);
    interrupter.join();
    COMM_EXPECT_EQ(sigaction(SIGUSR1, &original, nullptr), 0);
    COMM_EXPECT_EQ(result, 0);
    COMM_EXPECT_EQ(timeout.tv_sec, 0);
    COMM_EXPECT_EQ(timeout.tv_usec, 0);
    COMM_EXPECT_GE(elapsed, std::chrono::milliseconds(25));
    COMM_EXPECT_LT(elapsed, std::chrono::milliseconds(180));

    timeout.tv_usec = -1;
    COMM_EXPECT_EQ(Select::SelectEx(0, nullptr, nullptr, nullptr, &timeout), RET_ERROR);
    COMM_EXPECT_EQ(errno, EINVAL);
}
#endif
}

int main()
{
#if defined(COMM_OS_WINDOWS)
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        return 1;
    }
#endif
    const int result = COMM_RUN_ALL_TESTS();
#if defined(COMM_OS_WINDOWS)
    if (WSACleanup() != 0)
    {
        return 1;
    }
#endif
    return result;
}
