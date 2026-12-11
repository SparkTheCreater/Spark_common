/*!
    \file comm_socket.h
    \brief comm Socket Manager.
*/

#ifndef __COMM_SOCKET_H__
#define __COMM_SOCKET_H__

#include "comm_addr.h"
#include "comm_error.h"
#include "comm_select.h"

#include <chrono>
#include <climits>

#if defined(COMM_OS_WINDOWS)
#include "detail/comm_socket_win.h"
#define COMM_SOCKET_LEGACY(name, signature, args) \
    static int32 name signature \
    { \
        return name args; \
    }
#else
#include "detail/comm_socket_posix.h"
#include <netinet/tcp.h>
#define COMM_SOCKET_LEGACY(name, signature, args)
#endif

class Socket
{
public:
    // Use CreateNative on Win64: the legacy return type cannot carry every SOCKET.
    static int32 Create(int32 af, int32 type, int32 protocol)
    {
#if defined(COMM_OS_WINDOWS)
        return ToLegacy(CreateNative(af, type, protocol));
#else
        return CreateNative(af, type, protocol);
#endif
    }

    static COMM_SOCK_T CreateNative(int32 af, int32 type, int32 protocol)
    {
        const COMM_SOCK_T sock = ::socket(af, type, protocol);
#if defined(COMM_OS_POSIX)
        return comm::socket_detail::ProtectFromSigpipe(sock);
#else
        return sock;
#endif
    }

    COMM_SOCKET_LEGACY(Close, (int32 sock, bool bLinger = false), (Legacy(sock), bLinger))
    static int32 Close(COMM_SOCK_T sock, bool bLinger = false)
    {
        if (bLinger)
        {
            LingerOn(sock, 0);
        }
        return comm::socket_detail::Close(sock);
    }

    COMM_SOCKET_LEGACY(Bind, (int32 sock, const sockaddr* addr, int32 addrlen), (Legacy(sock), addr, addrlen))
    static int32 Bind(COMM_SOCK_T sock, const sockaddr* addr, int32 addrlen)
    {
        return addrlen < 0 ? comm::socket_detail::InvalidArgument() :
            ::bind(sock, addr, static_cast<SockLen>(addrlen));
    }

    COMM_SOCKET_LEGACY(Listen, (int32 sock, int32 backlog), (Legacy(sock), backlog))
    static int32 Listen(COMM_SOCK_T sock, int32 backlog)
    {
        return ::listen(sock, backlog);
    }

#if defined(COMM_OS_WINDOWS)
    static int32 Accept(int32 sock, sockaddr* addr, int32* addrlen)
    {
        return ToLegacy(Accept(Legacy(sock), addr, addrlen));
    }
#endif
    static COMM_SOCK_T Accept(COMM_SOCK_T sock, sockaddr* addr, int32* addrlen)
    {
        if (addrlen && *addrlen < 0)
        {
            comm::socket_detail::InvalidArgument();
            return COMM_INVALID_SOCKET;
        }
        SockLen len = addrlen ? static_cast<SockLen>(*addrlen) : 0;
        const COMM_SOCK_T accepted = ::accept(sock, addr, addrlen ? &len : nullptr);
        if (accepted != COMM_INVALID_SOCKET && addrlen)
        {
            *addrlen = static_cast<int32>(len);
        }
#if defined(COMM_OS_POSIX)
        return comm::socket_detail::ProtectFromSigpipe(accepted);
#else
        return accepted;
#endif
    }

    COMM_SOCKET_LEGACY(Connect, (int32 sock, const sockaddr* addr, int32 addrlen), (Legacy(sock), addr, addrlen))
    static int32 Connect(COMM_SOCK_T sock, const sockaddr* addr, int32 addrlen)
    {
        return addrlen < 0 ? comm::socket_detail::InvalidArgument() :
            ::connect(sock, addr, static_cast<SockLen>(addrlen));
    }

    COMM_SOCKET_LEGACY(Send, (int32 sock, const void* buf, int32 len, int32 flags),
                       (Legacy(sock), buf, len, flags))
    static int32 Send(COMM_SOCK_T sock, const void* buf, int32 len, int32 flags)
    {
        if (len < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
#if defined(COMM_OS_POSIX)
        flags = comm::socket_detail::SendFlags(flags);
#endif
        return static_cast<int32>(::send(sock, static_cast<const char*>(buf), len, flags));
    }

    COMM_SOCKET_LEGACY(Recv, (int32 sock, void* buf, int32 len, int32 flags), (Legacy(sock), buf, len, flags))
    static int32 Recv(COMM_SOCK_T sock, void* buf, int32 len, int32 flags)
    {
        return len < 0 ? comm::socket_detail::InvalidArgument() :
            static_cast<int32>(::recv(sock, static_cast<char*>(buf), len, flags));
    }

    COMM_SOCKET_LEGACY(SendTo, (int32 sock, const void* buf, int32 len, int32 flags,
                               const sockaddr* dest_addr, int32 addrlen),
                       (Legacy(sock), buf, len, flags, dest_addr, addrlen))
    static int32 SendTo(COMM_SOCK_T sock, const void* buf, int32 len, int32 flags,
                        const sockaddr* dest_addr, int32 addrlen)
    {
        if (len < 0 || addrlen < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
#if defined(COMM_OS_POSIX)
        flags = comm::socket_detail::SendFlags(flags);
#endif
        return static_cast<int32>(::sendto(sock, static_cast<const char*>(buf), len, flags, dest_addr,
                                           static_cast<SockLen>(addrlen)));
    }

    COMM_SOCKET_LEGACY(RecvFrom, (int32 sock, void* buf, int32 len, int32 flags,
                                 sockaddr* src_addr, int32* addrlen),
                       (Legacy(sock), buf, len, flags, src_addr, addrlen))
    static int32 RecvFrom(COMM_SOCK_T sock, void* buf, int32 len, int32 flags,
                          sockaddr* src_addr, int32* addrlen)
    {
        if (len < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        return WithLength(addrlen, [&](SockLen* length)
        {
            return static_cast<int32>(::recvfrom(sock, static_cast<char*>(buf), len, flags, src_addr, length));
        });
    }

    COMM_SOCKET_LEGACY(Setsockopt, (int32 sock, int32 level, int32 optname, const void* optval, int32 optlen),
                       (Legacy(sock), level, optname, optval, optlen))
    static int32 Setsockopt(COMM_SOCK_T sock, int32 level, int32 optname, const void* optval, int32 optlen)
    {
        return optlen < 0 ? comm::socket_detail::InvalidArgument() :
            ::setsockopt(sock, level, optname, static_cast<const char*>(optval), static_cast<SockLen>(optlen));
    }

    COMM_SOCKET_LEGACY(Getsockopt, (int32 sock, int32 level, int32 optname, void* optval, int32* optlen),
                       (Legacy(sock), level, optname, optval, optlen))
    static int32 Getsockopt(COMM_SOCK_T sock, int32 level, int32 optname, void* optval, int32* optlen)
    {
        return WithLength(optlen, [&](SockLen* length)
        {
            return ::getsockopt(sock, level, optname, static_cast<char*>(optval), length);
        });
    }

    COMM_SOCKET_LEGACY(GetSockName, (int32 sock, sockaddr* addr, int32* addrlen), (Legacy(sock), addr, addrlen))
    static int32 GetSockName(COMM_SOCK_T sock, sockaddr* addr, int32* addrlen)
    {
        return WithLength(addrlen, [&](SockLen* length)
        {
            return ::getsockname(sock, addr, length);
        });
    }

    COMM_SOCKET_LEGACY(GetPeerName, (int32 sock, sockaddr* addr, int32* addrlen), (Legacy(sock), addr, addrlen))
    static int32 GetPeerName(COMM_SOCK_T sock, sockaddr* addr, int32* addrlen)
    {
        return WithLength(addrlen, [&](SockLen* length)
        {
            return ::getpeername(sock, addr, length);
        });
    }

    COMM_SOCKET_LEGACY(SetNonBlock, (int32 sock, bool enabled), (Legacy(sock), enabled))
    static int32 SetNonBlock(COMM_SOCK_T sock, bool enabled)
    {
        return comm::socket_detail::SetNonBlock(sock, enabled);
    }

    COMM_SOCKET_LEGACY(SetNoDelay, (int32 sock, bool enabled), (Legacy(sock), enabled))
    static int32 SetNoDelay(COMM_SOCK_T sock, bool enabled)
    {
        return SetFlag(sock, IPPROTO_TCP, TCP_NODELAY, enabled);
    }

    COMM_SOCKET_LEGACY(SetSendBufSize, (int32 sock, int32 size), (Legacy(sock), size))
    static int32 SetSendBufSize(COMM_SOCK_T sock, int32 size)
    {
        return Setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
    }

    COMM_SOCKET_LEGACY(SetRecvBufSize, (int32 sock, int32 size), (Legacy(sock), size))
    static int32 SetRecvBufSize(COMM_SOCK_T sock, int32 size)
    {
        return Setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
    }

    COMM_SOCKET_LEGACY(SetBuffSize, (int32 sock, int32 rcv_size, int32 snd_size), (Legacy(sock), rcv_size, snd_size))
    static int32 SetBuffSize(COMM_SOCK_T sock, int32 rcv_size, int32 snd_size)
    {
        const int32 result = SetRecvBufSize(sock, rcv_size);
        return result != RET_OK ? result : SetSendBufSize(sock, snd_size);
    }

    COMM_SOCKET_LEGACY(SetReuseAddr, (int32 sock, bool enabled), (Legacy(sock), enabled))
    static int32 SetReuseAddr(COMM_SOCK_T sock, bool enabled)
    {
        return SetFlag(sock, SOL_SOCKET, SO_REUSEADDR, enabled);
    }

    COMM_SOCKET_LEGACY(LingerOn, (int32 sock, int32 timeout), (Legacy(sock), timeout))
    static int32 LingerOn(COMM_SOCK_T sock, int32 timeout)
    {
        if (timeout < 0 || static_cast<uint32>(timeout) > USHRT_MAX)
        {
            return comm::socket_detail::InvalidArgument();
        }
        linger value = {};
        value.l_onoff = 1;
        value.l_linger = static_cast<unsigned short>(timeout);
        return Setsockopt(sock, SOL_SOCKET, SO_LINGER, &value, sizeof(value));
    }

    static int32 MakeAddrByString(int32 af, const char* ip, uint16 port, void* pAddr)
    {
        if (!pAddr)
        {
            return comm::socket_detail::InvalidArgument();
        }
#if !defined(OS_SUPPORT_IPV6)
        // The legacy Socket factory also accepts native IPv6 addresses when
        // COMM_ADDR_T is configured to contain only IPv4.
        if (af == AF_INET6)
        {
            sockaddr_in6 addr = {};
#if defined(COMM_OS_APPLE)
            addr.sin6_len = sizeof(addr);
#endif
            addr.sin6_family = AF_INET6;
            addr.sin6_port = htons(port);
            addr.sin6_addr = in6addr_any;
            if (ip && *ip && inet_pton(AF_INET6, ip, &addr.sin6_addr) != 1)
            {
                return RET_ERROR;
            }
            std::memcpy(pAddr, &addr, sizeof(addr));
            return RET_OK;
        }
#endif
        COMM_ADDR_T address;
        if (CommAddr::MakeAddrByString(af, ip, port, &address) != RET_OK)
        {
            return RET_ERROR;
        }
        if (af == AF_INET)
        {
            std::memcpy(pAddr, &address.SA.sin4, sizeof(address.SA.sin4));
        }
#if defined(OS_SUPPORT_IPV6)
        else
        {
            std::memcpy(pAddr, &address.SA.sin6, sizeof(address.SA.sin6));
        }
#endif
        return RET_OK;
    }

    COMM_SOCKET_LEGACY(ConnectWithTimeout, (int32 sock, const sockaddr* addr, int32 addrlen, int32 timeout_ms),
                       (Legacy(sock), addr, addrlen, timeout_ms))
    // Negative timeouts are invalid; zero is one immediate readiness probe.
    // Winsock cannot query the original mode. This overload restores blocking
    // mode on Windows; use the explicit overload for a nonblocking socket.
    static int32 ConnectWithTimeout(COMM_SOCK_T sock, const sockaddr* addr, int32 addrlen, int32 timeout_ms)
    {
#if defined(COMM_OS_WINDOWS)
        return ConnectWithTimeout(sock, addr, addrlen, timeout_ms, false);
#else
        if (!addr || addrlen <= 0 || timeout_ms < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        const Deadline deadline(timeout_ms);
        int original_mode;
        bool restore;
        if (comm::socket_detail::BeginConnect(sock, original_mode, restore) != RET_OK)
        {
            return RET_ERROR;
        }
        const int32 result = CompleteConnect(sock, addr, addrlen, deadline);
        const int32 error = GetLastError();
        if (restore && comm::socket_detail::RestoreConnect(sock, original_mode) != RET_OK && result == RET_OK)
        {
            return RET_ERROR;
        }
        return Finish(result, error);
#endif
    }

#if defined(COMM_OS_WINDOWS)
    static int32 ConnectWithTimeout(COMM_SOCK_T sock, const sockaddr* addr, int32 addrlen,
                                    int32 timeout_ms, bool originally_nonblocking)
    {
        if (!addr || addrlen <= 0 || timeout_ms < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        const Deadline deadline(timeout_ms);
        if (!originally_nonblocking && SetNonBlock(sock, true) != RET_OK)
        {
            return RET_ERROR;
        }
        const int32 result = CompleteConnect(sock, addr, addrlen, deadline);
        const int32 error = GetLastError();
        if (!originally_nonblocking && SetNonBlock(sock, false) != RET_OK && result == RET_OK)
        {
            return RET_ERROR;
        }
        return Finish(result, error);
    }
#endif

    COMM_SOCKET_LEGACY(Sendn, (int32 sock, const void* buf, int32 len, int32 timeout_ms = 0),
                       (Legacy(sock), buf, len, timeout_ms))
    // Positive timeout_ms bounds the whole transfer; nonpositive means no deadline.
    // A timed operation temporarily changes the socket mode: nonblocking on POSIX,
    // its direction's socket timeout on Windows. Do not perform concurrent I/O on
    // the same socket in that direction while it runs.
    static int32 Sendn(COMM_SOCK_T sock, const void* buf, int32 len, int32 timeout_ms = 0)
    {
        if (!buf || len < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        return Transfer(sock, static_cast<const char*>(buf), nullptr, len, timeout_ms);
    }

    // Returns len on success, the bytes received on EOF, or -1 on error/timeout.
    static int32 Recvn(COMM_SOCK_T sock, void* buf, int32 len, int32 timeout_ms = 0)
    {
        if (!buf || len < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        return Transfer(sock, nullptr, static_cast<char*>(buf), len, timeout_ms);
    }

    static int32 Shutdown(COMM_SOCK_T sock, int32 how)
    {
        return ::shutdown(sock, how);
    }

    static int32 SetKeepAlive(COMM_SOCK_T sock, bool enable)
    {
        return SetFlag(sock, SOL_SOCKET, SO_KEEPALIVE, enable);
    }

    static int32 SetRecvTimeout(COMM_SOCK_T sock, uint32 timeout_ms)
    {
        return comm::socket_detail::SetIoTimeout(sock, SO_RCVTIMEO, timeout_ms);
    }

    static int32 SetSendTimeout(COMM_SOCK_T sock, uint32 timeout_ms)
    {
        return comm::socket_detail::SetIoTimeout(sock, SO_SNDTIMEO, timeout_ms);
    }

    static int32 SetReusePort(COMM_SOCK_T sock, bool enable)
    {
#if defined(COMM_OS_POSIX) && defined(SO_REUSEPORT)
        return SetFlag(sock, SOL_SOCKET, SO_REUSEPORT, enable);
#else
        COMM_UNUSED(sock);
        COMM_UNUSED(enable);
        return COMM_NOSUPPORT;
#endif
    }

    COMM_SOCKET_LEGACY(SetMultiCastTTL, (int32 sock, int32 ttl), (Legacy(sock), ttl))
    static int32 SetMultiCastTTL(COMM_SOCK_T sock, int32 ttl)
    {
#if defined(COMM_OS_WINDOWS)
        const DWORD value = static_cast<DWORD>(ttl);
#else
        const unsigned char value = static_cast<unsigned char>(ttl);
#endif
        return Setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &value, sizeof(value));
    }

    COMM_SOCKET_LEGACY(JoinMultiCastGroup, (int32 sock, COMM_ADDR_T* local, COMM_ADDR_T* group),
                       (Legacy(sock), local, group))
    static int32 JoinMultiCastGroup(COMM_SOCK_T sock, COMM_ADDR_T* local, COMM_ADDR_T* group)
    {
        if (!group)
        {
            return comm::socket_detail::InvalidArgument();
        }
        if (group->SA.sin4.sin_family == AF_INET)
        {
            ip_mreq request = {};
            request.imr_multiaddr = group->SA.sin4.sin_addr;
            request.imr_interface.s_addr = local ? local->SA.sin4.sin_addr.s_addr : htonl(INADDR_ANY);
            return Setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &request, sizeof(request));
        }
#if defined(OS_SUPPORT_IPV6)
        if (group->SA.sin6.sin6_family == AF_INET6)
        {
            ipv6_mreq request = {};
            request.ipv6mr_multiaddr = group->SA.sin6.sin6_addr;
            return Setsockopt(sock, IPPROTO_IPV6, IPV6_JOIN_GROUP, &request, sizeof(request));
        }
#endif
        return comm::socket_detail::InvalidArgument();
    }

    static int32 Init()
    {
#if defined(COMM_OS_WINDOWS)
        return comm::socket_detail::Startup();
#else
        return RET_OK;
#endif
    }

    static int32 Cleanup()
    {
#if defined(COMM_OS_WINDOWS)
        return comm::socket_detail::Cleanup();
#else
        return RET_OK;
#endif
    }

    static int32 GetLastError()
    {
        return comm::socket_detail::LastError();
    }

    static comm::ErrorCode GetLastErrorCode()
    {
        return comm::socket_detail::MapError(GetLastError());
    }

private:
    typedef comm::socket_detail::SockLen SockLen;

#if defined(COMM_OS_WINDOWS)
    static COMM_SOCK_T Legacy(int32 sock)
    {
        return comm::socket_detail::LegacyHandle(sock);
    }

    static int32 ToLegacy(COMM_SOCK_T sock)
    {
        const int32 result = static_cast<int32>(sock);
        if (Legacy(result) != sock)
        {
            Close(sock);
            comm::socket_detail::SetLastError(WSAEMFILE);
            return RET_ERROR;
        }
        return result;
    }
#endif

    template <typename Call>
    static int32 WithLength(int32* size, Call call)
    {
        if (size && *size < 0)
        {
            return comm::socket_detail::InvalidArgument();
        }
        SockLen length = size ? static_cast<SockLen>(*size) : 0;
        const int32 result = call(size ? &length : nullptr);
        if (result >= 0 && size)
        {
            *size = static_cast<int32>(length);
        }
        return result;
    }

    static int32 SetFlag(COMM_SOCK_T sock, int32 level, int32 option, bool enabled)
    {
        const int value = enabled ? 1 : 0;
        return Setsockopt(sock, level, option, &value, sizeof(value));
    }

    class Deadline
    {
    public:
        explicit Deadline(int32 ms)
            : ms_(ms), end_(Clock::now() + std::chrono::milliseconds(ms > 0 ? ms : 0))
        {
        }

        int32 Remaining() const
        {
            if (ms_ <= 0)
            {
                return ms_;
            }
            const auto left = end_ - Clock::now();
            if (left <= Clock::duration::zero())
            {
                return 0;
            }
            const auto rounded = std::chrono::duration_cast<std::chrono::milliseconds>(left);
            return static_cast<int32>(rounded.count() + (rounded < left ? 1 : 0));
        }

    private:
        typedef std::chrono::steady_clock Clock;
        int32 ms_;
        Clock::time_point end_;
    };

    static int32 Wait(COMM_SOCK_T sock, bool write, const Deadline& deadline)
    {
        for (;;)
        {
            const int32 result = comm::socket_detail::WaitOnce(sock, write, deadline.Remaining());
            if (result > 0)
            {
                return RET_OK;
            }
            if (result < 0 && !comm::socket_detail::Interrupted(GetLastError()))
            {
                return RET_ERROR;
            }
            if (result == 0 || deadline.Remaining() == 0)
            {
                return comm::socket_detail::TimedOut();
            }
        }
    }

    static int32 CompleteConnect(COMM_SOCK_T sock, const sockaddr* addr, int32 addrlen, const Deadline& deadline)
    {
        if (Connect(sock, addr, addrlen) == RET_OK)
        {
            return RET_OK;
        }
        if (!comm::socket_detail::ConnectPending(GetLastError()) || Wait(sock, true, deadline) != RET_OK)
        {
            return RET_ERROR;
        }
        int error = 0;
        int32 length = sizeof(error);
        if (Getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &length) != RET_OK)
        {
            return RET_ERROR;
        }
        return Finish(error == 0 ? RET_OK : RET_ERROR, error);
    }

    static int32 Finish(int32 result, int32 error)
    {
        if (result < 0)
        {
            comm::socket_detail::SetLastError(error);
        }
        return result;
    }

    static int32 Transfer(COMM_SOCK_T sock, const char* input, char* output, int32 len, int32 timeout_ms)
    {
        if (len == 0)
        {
            return 0;
        }
        const Deadline deadline(timeout_ms > 0 ? timeout_ms : -1);
#if defined(COMM_OS_WINDOWS)
        if (timeout_ms > 0)
        {
            const int option = input ? SO_SNDTIMEO : SO_RCVTIMEO;
            DWORD original = 0;
            int32 size = sizeof(original);
            if (Getsockopt(sock, SOL_SOCKET, option, &original, &size) != RET_OK)
            {
                return RET_ERROR;
            }
            const int32 result = TransferLoop(sock, input, output, len, deadline, option);
            const int32 error = GetLastError();
            if (comm::socket_detail::SetIoTimeout(sock, option, original) != RET_OK && result >= 0)
            {
                return RET_ERROR;
            }
            return Finish(result, error);
        }
#endif
#if defined(COMM_OS_POSIX)
        if (timeout_ms > 0)
        {
            int original_mode = 0;
            bool restore = false;
            if (comm::socket_detail::BeginNonBlock(sock, original_mode, restore) != RET_OK)
            {
                return RET_ERROR;
            }
            const int32 result = TransferLoop(sock, input, output, len, deadline, 0);
            const int32 error = GetLastError();
            if (restore && comm::socket_detail::RestoreMode(sock, original_mode) != RET_OK && result >= 0)
            {
                return RET_ERROR;
            }
            return Finish(result, error);
        }
#endif
        return TransferLoop(sock, input, output, len, deadline, 0);
    }

    static int32 TransferLoop(COMM_SOCK_T sock, const char* input, char* output,
                              int32 len, const Deadline& deadline, int option)
    {
#if defined(COMM_OS_POSIX)
        COMM_UNUSED(option);
#endif
        int32 total = 0;
        while (total < len)
        {
            const int32 remaining = deadline.Remaining();
            if (remaining == 0)
            {
                return comm::socket_detail::TimedOut();
            }
            int32 flags = 0;
#if defined(COMM_OS_POSIX)
            if (remaining > 0)
            {
                flags = MSG_DONTWAIT;
            }
#else
            if (option != 0)
            {
                if (Wait(sock, input != nullptr, deadline) != RET_OK)
                {
                    return RET_ERROR;
                }
                const int32 ready_remaining = deadline.Remaining();
                if (ready_remaining == 0)
                {
                    return comm::socket_detail::TimedOut();
                }
                if (comm::socket_detail::SetIoTimeout(sock, option, static_cast<uint32>(ready_remaining)) != RET_OK)
                {
                    return RET_ERROR;
                }
            }
#endif
            const int32 count = input ? Send(sock, input + total, len - total, flags) :
                                        Recv(sock, output + total, len - total, flags);
            if (count > 0)
            {
                total += count;
                continue;
            }
            if (count == 0)
            {
                return input ? RET_ERROR : total;
            }
            const int32 error = GetLastError();
            if (comm::socket_detail::Interrupted(error))
            {
                continue;
            }
            if (!comm::socket_detail::WouldBlock(error) || Wait(sock, input != nullptr, deadline) != RET_OK)
            {
                return RET_ERROR;
            }
        }
        return total;
    }
};

#undef COMM_SOCKET_LEGACY

#endif
