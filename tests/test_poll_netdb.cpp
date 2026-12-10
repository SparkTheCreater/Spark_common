#include "comm_poll.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_) || defined(POLLIN)
#error comm_poll.h must not include native networking headers
#endif

#include "comm_socket.h"
#include "test_framework.h"

#include <chrono>
#include <type_traits>
#include <utility>

namespace
{
static_assert(!std::is_copy_constructible<comm::Poller>::value, "Poller must be noncopyable");
static_assert(std::is_move_constructible<comm::Poller>::value, "Poller must be movable");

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

COMM_TEST(poll_empty_and_entry_lifecycle)
{
    comm::Poller poller;
    comm::ErrorCode error = comm::ErrorCode::kError;
    std::vector<comm::PollEntry> ready(1);
    const auto start = std::chrono::steady_clock::now();
    COMM_EXPECT_EQ(poller.Wait(20, ready, &error), 0);
    COMM_EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(15));
    COMM_EXPECT_TRUE(ready.empty());
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
    COMM_EXPECT_EQ(poller.Wait(0, ready, &error), 0);
    COMM_EXPECT_EQ(poller.Wait(-1, ready, &error), RET_ERROR);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(poller.Add(comm::kInvalidPollHandle, comm::kPollNone, nullptr, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kInvalidArg);

    const TestSocket socket(Socket::CreateNative(AF_INET, SOCK_DGRAM, 0));
    COMM_ASSERT_TRUE(socket.fd != COMM_INVALID_SOCKET);
    const comm::PollHandle handle = static_cast<comm::PollHandle>(socket.fd);
    int user = 7;
    COMM_EXPECT_FALSE(poller.Update(handle, comm::kPollRead, nullptr, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kNotFound);
    COMM_ASSERT_TRUE(poller.Add(handle, comm::kPollRead, &user, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
    COMM_EXPECT_FALSE(poller.Add(handle, comm::kPollRead, &user, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kAlreadyExists);
    COMM_EXPECT_EQ(poller.Size(), 1u);
    COMM_EXPECT_TRUE(poller.Update(handle, comm::kPollWrite, nullptr, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);

    comm::Poller moved(std::move(poller));
    COMM_EXPECT_EQ(moved.Size(), 1u);
    COMM_EXPECT_TRUE(moved.Remove(handle, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
    COMM_EXPECT_FALSE(moved.Remove(handle, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kNotFound);
    COMM_EXPECT_EQ(moved.Size(), 0u);
    COMM_EXPECT_TRUE(moved.Add(handle, comm::kPollRead));
    moved.Clear();
    COMM_EXPECT_EQ(moved.Size(), 0u);
}

COMM_TEST(poll_tcp_read_write_and_close)
{
    const TestSocket listener(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    const TestSocket client(Socket::CreateNative(AF_INET, SOCK_STREAM, 0));
    COMM_ASSERT_TRUE(listener.fd != COMM_INVALID_SOCKET && client.fd != COMM_INVALID_SOCKET);
    sockaddr_in local = {};
    sockaddr* addr = reinterpret_cast<sockaddr*>(&local);
    int32 length = sizeof(local);
    COMM_ASSERT_EQ(Socket::MakeAddrByString(AF_INET, "127.0.0.1", 0, &local), RET_OK);
    COMM_ASSERT_EQ(Socket::Bind(listener.fd, addr, length), RET_OK);
    COMM_ASSERT_EQ(Socket::Listen(listener.fd, 1), RET_OK);
    COMM_ASSERT_EQ(Socket::GetSockName(listener.fd, addr, &length), RET_OK);
    COMM_ASSERT_EQ(Socket::ConnectWithTimeout(client.fd, addr, length, 1000), RET_OK);

    comm::Poller poller;
    comm::ErrorCode error = comm::ErrorCode::kError;
    int user_data = 7;
    const comm::PollHandle handle = static_cast<comm::PollHandle>(client.fd);
    std::vector<comm::PollEntry> ready;
    {
        const TestSocket peer(Socket::Accept(listener.fd, nullptr, nullptr));
        COMM_ASSERT_TRUE(peer.fd != COMM_INVALID_SOCKET);
        COMM_ASSERT_TRUE(poller.Add(handle, comm::kPollWrite, nullptr, &error));
        COMM_ASSERT_EQ(poller.Wait(1000, ready, &error), 1);
        COMM_ASSERT_EQ(ready.size(), 1u);
        COMM_EXPECT_NE(ready.front().revents & comm::kPollWrite, 0u);
        COMM_EXPECT_EQ(ready.front().fd, handle);
        COMM_EXPECT_EQ(ready.front().user_data, nullptr);
        COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
        COMM_ASSERT_TRUE(poller.Update(handle, comm::kPollRead, &user_data, &error));
        COMM_EXPECT_EQ(poller.Wait(0, ready, &error), 0);
        COMM_ASSERT_EQ(Socket::Sendn(peer.fd, "x", 1, 1000), 1);
        COMM_ASSERT_EQ(poller.Wait(1000, ready, &error), 1);
        COMM_ASSERT_EQ(ready.size(), 1u);
        COMM_EXPECT_NE(ready.front().revents & comm::kPollRead, 0u);
        COMM_EXPECT_EQ(ready.front().user_data, &user_data);
        char data = 0;
        COMM_EXPECT_EQ(Socket::Recvn(client.fd, &data, 1, 1000), 1);
        COMM_EXPECT_EQ(data, 'x');
    }
    COMM_ASSERT_EQ(poller.Wait(1000, ready, &error), 1);
    COMM_ASSERT_EQ(ready.size(), 1u);
    COMM_EXPECT_NE(ready.front().revents & (comm::kPollHup | comm::kPollRead), 0u);
    char data = 0;
    COMM_EXPECT_EQ(Socket::Recvn(client.fd, &data, 1, 1000), 0);
}
}

int main()
{
    if (Socket::Init() != RET_OK)
    {
        return 1;
    }
    const int result = COMM_RUN_ALL_TESTS();
    return Socket::Cleanup() == RET_OK ? result : 1;
}
