#include "comm_addr.h"
#include "comm_select.h"
#include "comm_socket.h"
#include "test_framework.h"

#include <atomic>
#include <chrono>
#include <cstring>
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

class TestSocket
{
public:
    explicit TestSocket(COMM_SOCK_T handle) : fd(handle)
    {
    }

    ~TestSocket()
    {
        if (fd != COMM_INVALID_SOCKET)
        {
            Socket::Close(fd);
        }
    }

    TestSocket(const TestSocket&) = delete;
    TestSocket& operator=(const TestSocket&) = delete;
    const COMM_SOCK_T fd;
};

struct Loopback
{
    sockaddr_in native = {};

    bool Bind(COMM_SOCK_T sock)
    {
        int32 length = sizeof(native);
        return Socket::MakeAddrByString(AF_INET, "127.0.0.1", 0, &native) == RET_OK &&
               Socket::Bind(sock, Address(), length) == RET_OK &&
               Socket::GetSockName(sock, Address(), &length) == RET_OK;
    }

    sockaddr* Address()
    {
        return reinterpret_cast<sockaddr*>(&native);
    }
};

COMM_TEST(tcp_select_and_stream_transfers)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    COMM_ASSERT_TRUE(listener.fd != COMM_INVALID_SOCKET && client.fd != COMM_INVALID_SOCKET);
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(listener.fd));
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    COMM_ASSERT_EQ(Socket::SetNonBlock(client.fd, true), RET_OK);
#if defined(COMM_OS_WINDOWS)
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, local.Address(), sizeof(local.native), 1000, true), RET_OK);
#else
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, local.Address(), sizeof(local.native), 1000), RET_OK);
    const int flags = fcntl(client.fd, F_GETFL, 0);
    COMM_EXPECT_TRUE(flags >= 0 && (flags & O_NONBLOCK) != 0);
#endif
    const TestSocket peer(Socket::Accept(listener.fd, nullptr, nullptr));
    COMM_ASSERT_TRUE(peer.fd != COMM_INVALID_SOCKET);
    COMM_ASSERT_EQ(Socket::SetRecvTimeout(client.fd, 300), RET_OK);
    COMM_ASSERT_EQ(Socket::SetSendTimeout(client.fd, 300), RET_OK);
    COMM_ASSERT_EQ(Socket::SetKeepAlive(client.fd, true), RET_OK);
    int32 keep_alive = 0;
    int32 option_len = sizeof(keep_alive);
    COMM_ASSERT_EQ(Socket::Getsockopt(client.fd, SOL_SOCKET, SO_KEEPALIVE, &keep_alive, &option_len), RET_OK);
    COMM_EXPECT_NE(keep_alive, 0);
    COMM_ASSERT_EQ(Socket::SetSendBufSize(client.fd, 4096), RET_OK);
    COMM_EXPECT_EQ(Socket::LingerOn(client.fd, -1), RET_ERROR);

    char byte = 0;
    COMM_EXPECT_EQ(Socket::Recv(client.fd, &byte, 1, 0), RET_ERROR);
    COMM_EXPECT_EQ(Socket::GetLastErrorCode(), comm::ErrorCode::kWouldBlock);

#if defined(COMM_OS_WINDOWS)
    const int32 nfds = 0;
#else
    COMM_ASSERT_TRUE(peer.fd < FD_SETSIZE);
    const int32 nfds = peer.fd + 1;
#endif
    fd_set readers;
    FD_ZERO(&readers);
    FD_SET(peer.fd, &readers);
    timeval timeout = {0, 10000};
    COMM_EXPECT_EQ(Select::SelectEx(nfds, &readers, nullptr, nullptr, &timeout), 0);
    COMM_EXPECT_EQ(Select::IsSet(peer.fd, &readers), 0);

    COMM_ASSERT_EQ(Socket::Sendn(client.fd, "x", 1, 1000), 1);
    FD_SET(peer.fd, &readers);
    timeout.tv_sec = 1;
    timeout.tv_usec = 0;
    COMM_ASSERT_EQ(Select::SelectEx(nfds, &readers, nullptr, nullptr, &timeout), 1);
    COMM_EXPECT_NE(Select::IsSet(peer.fd, &readers), 0);
    COMM_EXPECT_EQ(Socket::Recvn(peer.fd, &byte, 1, 1000), 1);
    COMM_EXPECT_EQ(byte, 'x');

    const int32 size = 512 * 1024;
    std::vector<char> input(size);
    std::vector<char> output(size + 1);
    for (int32 i = 0; i < size; ++i)
    {
        input[i] = static_cast<char>(i % 127);
    }
    int32 received = RET_ERROR;
    std::thread reader([&]
    {
        received = Socket::Recvn(peer.fd, output.data(), size + 1, 3000);
    });
    const int32 sent = Socket::Sendn(client.fd, input.data(), size, 3000);
    const int32 shutdown = Socket::Shutdown(client.fd, COMM_SHUT_WR);
    reader.join();
    COMM_EXPECT_EQ(sent, size);
    COMM_EXPECT_EQ(shutdown, RET_OK);
    COMM_EXPECT_EQ(received, size);
    COMM_EXPECT_EQ(std::memcmp(input.data(), output.data(), input.size()), 0);
    COMM_EXPECT_EQ(Socket::Recvn(peer.fd, &byte, 1, 1000), 0);
    COMM_EXPECT_EQ(Socket::Sendn(client.fd, &byte, 0), 0);
    COMM_EXPECT_EQ(Socket::Sendn(client.fd, &byte, -1), RET_ERROR);
    COMM_EXPECT_EQ(Socket::Recvn(peer.fd, nullptr, 1), RET_ERROR);
    COMM_EXPECT_EQ(Socket::Sendn(client.fd, nullptr, 0), RET_ERROR);
}

COMM_TEST(connect_refused_and_udp_datagrams)
{
    const TestSocket unlistening(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    COMM_ASSERT_TRUE(unlistening.fd != COMM_INVALID_SOCKET && client.fd != COMM_INVALID_SOCKET);
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(unlistening.fd));
    Loopback refused = local;
#if defined(COMM_OS_APPLE)
    // macOS does not send RST for a bound but non-listening socket: the SYN is
    // dropped and connect times out. Use an ephemeral port that is truly unbound.
    {
        const TestSocket scratch(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
        COMM_ASSERT_TRUE(scratch.fd != COMM_INVALID_SOCKET);
        COMM_ASSERT_TRUE(refused.Bind(scratch.fd));
    }
#endif
    COMM_EXPECT_EQ(Socket::ConnectWithTimeout(client.fd, refused.Address(), sizeof(refused.native), -1), RET_ERROR);
    COMM_EXPECT_EQ(Socket::GetLastErrorCode(), comm::ErrorCode::kInvalidArg);
    const auto start = std::chrono::steady_clock::now();
    const int32 result = Socket::ConnectWithTimeout(client.fd, refused.Address(), sizeof(refused.native), 5000);
    const auto error = Socket::GetLastErrorCode();
    COMM_EXPECT_EQ(result, RET_ERROR);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kConnRefused);
#if defined(COMM_OS_WINDOWS)
    // Windows retries TCP SYN on refused loopback ports for ~2 seconds before reporting WSAECONNREFUSED.
    COMM_EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(4));
#else
    COMM_EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
#endif
#if defined(COMM_OS_POSIX)
    const int flags = fcntl(client.fd, F_GETFL, 0);
    COMM_EXPECT_TRUE(flags >= 0 && (flags & O_NONBLOCK) == 0);
#endif

    const TestSocket sender(Socket::CreateNative(AF_INET, SOCK_DGRAM, 0));
    const TestSocket receiver(Socket::CreateNative(AF_INET, SOCK_DGRAM, 0));
    COMM_ASSERT_TRUE(sender.fd != COMM_INVALID_SOCKET && receiver.fd != COMM_INVALID_SOCKET);
    COMM_ASSERT_TRUE(local.Bind(receiver.fd));
    COMM_ASSERT_EQ(Socket::SetRecvTimeout(receiver.fd, 1000), RET_OK);
    COMM_ASSERT_EQ(Socket::SendTo(sender.fd, "udp", 3, 0, local.Address(), sizeof(local.native)), 3);
    char data[4] = {};
    Loopback source;
    int32 length = sizeof(source.native);
    COMM_EXPECT_EQ(Socket::RecvFrom(receiver.fd, data, sizeof(data), 0, source.Address(), &length), 3);
    COMM_EXPECT_STREQ(data, "udp");
    COMM_EXPECT_EQ(source.native.sin_family, AF_INET);
}

COMM_TEST(receive_deadline_is_not_reset_by_partial_progress)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(listener.fd));
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, local.Address(), sizeof(local.native), 1000), RET_OK);
    const TestSocket peer(Socket::Accept(listener.fd, nullptr, nullptr));
    COMM_ASSERT_TRUE(peer.fd != COMM_INVALID_SOCKET);

    std::thread writer([&]
    {
        for (int i = 0; i < 10; ++i)
        {
            Socket::Send(client.fd, "x", 1, 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        Socket::Shutdown(client.fd, COMM_SHUT_WR);
    });
    char output[10];
    const auto start = std::chrono::steady_clock::now();
    const int32 result = Socket::Recvn(peer.fd, output, sizeof(output), 75);
    const auto error = Socket::GetLastErrorCode();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    writer.join();
    COMM_EXPECT_EQ(result, RET_ERROR);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kTimedOut);
    COMM_EXPECT_GE(elapsed, std::chrono::milliseconds(65));
    COMM_EXPECT_LT(elapsed, std::chrono::milliseconds(175));
}

COMM_TEST(send_deadline_applies_to_a_blocking_socket)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(listener.fd));
    COMM_ASSERT_EQ(Socket::SetRecvBufSize(listener.fd, 4096), RET_OK);
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, local.Address(), sizeof(local.native), 1000), RET_OK);
    const TestSocket peer(Socket::Accept(listener.fd, nullptr, nullptr));
    COMM_ASSERT_TRUE(peer.fd != COMM_INVALID_SOCKET);
#if defined(COMM_OS_WINDOWS)
    // Winsock loopback can buffer the whole write with a nonzero SO_SNDBUF.
    COMM_ASSERT_EQ(Socket::SetSendBufSize(client.fd, 0), RET_OK);
#else
    COMM_ASSERT_EQ(Socket::SetSendBufSize(client.fd, 4096), RET_OK);
#endif
    // Keep the socket timeout far above the library deadline: this test measures
    // Sendn's own deadline. On Darwin MSG_DONTWAIT does not stop a blocking send
    // from blocking, so the socket timeout must not be what bounds the call.
    COMM_ASSERT_EQ(Socket::SetSendTimeout(client.fd, 5000), RET_OK);
    const int32 size = 2 * 1024 * 1024;
    const std::vector<char> input(size, 'x');
    const auto start = std::chrono::steady_clock::now();
    const int32 result = Socket::Sendn(client.fd, input.data(), size, 60);
    const auto error = Socket::GetLastErrorCode();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    COMM_EXPECT_EQ(result, RET_ERROR);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kTimedOut);
    COMM_EXPECT_GE(elapsed, std::chrono::milliseconds(50));
    COMM_EXPECT_LT(elapsed, std::chrono::milliseconds(800));
#if defined(COMM_OS_POSIX)
    const int flags = fcntl(client.fd, F_GETFL, 0);
    COMM_EXPECT_TRUE(flags >= 0 && (flags & O_NONBLOCK) == 0);
#endif
#if defined(COMM_OS_WINDOWS)
    DWORD timeout = 0;
    int32 length = sizeof(timeout);
    COMM_EXPECT_EQ(Socket::Getsockopt(client.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, &length), RET_OK);
    COMM_EXPECT_EQ(timeout, 5000UL);
#endif
}

#if defined(COMM_OS_POSIX)
COMM_TEST(connect_supports_high_fds)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(listener.fd));
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    const TestSocket high(fcntl(client.fd, F_DUPFD, FD_SETSIZE));
    if (high.fd == COMM_INVALID_SOCKET && (errno == EINVAL || errno == EMFILE))
    {
        // The process descriptor limit may be at or below FD_SETSIZE.
        return;
    }
    COMM_ASSERT_TRUE(high.fd >= FD_SETSIZE);
    COMM_EXPECT_EQ(Socket::ConnectWithTimeout(high.fd, local.Address(), sizeof(local.native), 1000), RET_OK);
}

COMM_TEST(peer_close_does_not_raise_sigpipe)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    Loopback local;
    COMM_ASSERT_TRUE(local.Bind(listener.fd));
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, local.Address(), sizeof(local.native), 1000), RET_OK);
    {
        const TestSocket peer(Socket::Accept(listener.fd, nullptr, nullptr));
        COMM_ASSERT_TRUE(peer.fd != COMM_INVALID_SOCKET);
        COMM_ASSERT_EQ(Socket::LingerOn(peer.fd, 0), RET_OK);
    }
    char value = 'x';
    COMM_EXPECT_NE(Socket::Recvn(client.fd, &value, 1, 1000), 1);
    struct sigaction current = {};
    struct sigaction previous = {};
    current.sa_handler = SIG_DFL;
    COMM_ASSERT_EQ(sigemptyset(&current.sa_mask), 0);
    COMM_ASSERT_EQ(sigaction(SIGPIPE, &current, &previous), 0);
    COMM_EXPECT_EQ(Socket::Send(client.fd, &value, 1, 0), RET_ERROR);
    COMM_EXPECT_EQ(Socket::Sendn(client.fd, &value, 1, 1000), RET_ERROR);
    COMM_EXPECT_EQ(sigaction(SIGPIPE, &previous, nullptr), 0);
}
#endif

COMM_TEST(address_strings_are_thread_local)
{
    static constexpr int count = 8;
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
    if (Socket::Init() != RET_OK)
    {
        return 1;
    }
    const int result = COMM_RUN_ALL_TESTS();
    if (Socket::Cleanup() != RET_OK)
    {
        return 1;
    }
    return result;
}
