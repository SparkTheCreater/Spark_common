#ifndef COMM_SOCKET_POSIX_H
#define COMM_SOCKET_POSIX_H

#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#ifndef COMM_INVALID_SOCKET
#define COMM_INVALID_SOCKET (-1)
#endif

#define COMM_SHUT_RD SHUT_RD
#define COMM_SHUT_WR SHUT_WR
#define COMM_SHUT_RDWR SHUT_RDWR

namespace comm
{
namespace socket_detail
{
typedef socklen_t SockLen;

inline int32 LastError()
{
    return errno;
}

inline void SetLastError(int32 error)
{
    errno = error;
}

inline int32 InvalidArgument()
{
    SetLastError(EINVAL);
    return RET_ERROR;
}

inline int32 TimedOut()
{
    SetLastError(ETIMEDOUT);
    return RET_ERROR;
}

inline bool Interrupted(int32 error)
{
    return error == EINTR;
}

inline bool WouldBlock(int32 error)
{
    return error == EAGAIN || error == EWOULDBLOCK;
}

inline int32 Close(COMM_SOCK_T sock)
{
    return ::close(sock);
}

inline COMM_SOCK_T ProtectFromSigpipe(COMM_SOCK_T sock)
{
#if defined(SO_NOSIGPIPE)
    if (sock != COMM_INVALID_SOCKET)
    {
        const int enabled = 1;
        if (::setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0)
        {
            const int error = errno;
            Close(sock);
            errno = error;
            return COMM_INVALID_SOCKET;
        }
    }
#endif
    return sock;
}

inline int32 SendFlags(int32 flags)
{
#if defined(MSG_NOSIGNAL)
    return flags | MSG_NOSIGNAL;
#else
    return flags;
#endif
}

inline int32 SetNonBlock(COMM_SOCK_T sock, bool enabled)
{
    const int flags = ::fcntl(sock, F_GETFL, 0);
    if (flags == -1)
    {
        return RET_ERROR;
    }
    const int desired = enabled ? flags | O_NONBLOCK : flags & ~O_NONBLOCK;
    return flags == desired ? RET_OK : ::fcntl(sock, F_SETFL, desired);
}

// Darwin's send() ignores MSG_DONTWAIT on a blocking socket, so a transfer with
// a deadline must switch the socket to nonblocking mode for the duration of the
// call. The original mode is restored before returning.
inline int32 BeginNonBlock(COMM_SOCK_T sock, int& original_mode, bool& restore)
{
    original_mode = ::fcntl(sock, F_GETFL, 0);
    if (original_mode == -1)
    {
        return RET_ERROR;
    }
    restore = (original_mode & O_NONBLOCK) == 0;
    return restore ? ::fcntl(sock, F_SETFL, original_mode | O_NONBLOCK) : RET_OK;
}

inline int32 RestoreMode(COMM_SOCK_T sock, int original_mode)
{
    return ::fcntl(sock, F_SETFL, original_mode);
}

inline int32 BeginConnect(COMM_SOCK_T sock, int& original_mode, bool& restore)
{
    return BeginNonBlock(sock, original_mode, restore);
}

inline int32 RestoreConnect(COMM_SOCK_T sock, int original_mode)
{
    return RestoreMode(sock, original_mode);
}

inline bool ConnectPending(int32 error)
{
    return error == EINPROGRESS || error == EALREADY || error == EINTR;
}

inline int32 WaitOnce(COMM_SOCK_T sock, bool write, int32 timeout_ms)
{
    pollfd entry = {sock, write ? static_cast<short>(POLLOUT) : static_cast<short>(POLLIN), 0};
    const int result = ::poll(&entry, 1, timeout_ms);
    if (result > 0 && (entry.revents & POLLNVAL))
    {
        errno = EBADF;
        return RET_ERROR;
    }
    return result;
}

inline int32 SetIoTimeout(COMM_SOCK_T sock, int option, uint32 timeout_ms)
{
    timeval value = {};
    value.tv_sec = static_cast<decltype(value.tv_sec)>(timeout_ms / 1000);
    value.tv_usec = static_cast<decltype(value.tv_usec)>((timeout_ms % 1000) * 1000);
    return ::setsockopt(sock, SOL_SOCKET, option, &value, sizeof(value));
}

inline comm::ErrorCode MapError(int32 error)
{
    typedef comm::ErrorCode Code;
    if (WouldBlock(error) || error == EINPROGRESS || error == EALREADY)
    {
        return Code::kWouldBlock;
    }
    switch (error)
    {
        case 0: return Code::kOk;
        case EAFNOSUPPORT:
        case EPROTONOSUPPORT:
        case EOPNOTSUPP: return Code::kNotSupported;
        case ETIMEDOUT: return Code::kTimedOut;
        case EINVAL:
        case EFAULT: return Code::kInvalidArg;
        case EINTR: return Code::kInterrupted;
        case EACCES:
        case EPERM: return Code::kPermissionDenied;
        case ENOENT: return Code::kNotFound;
        case ENOMEM:
        case ENOBUFS: return Code::kOutOfMemory;
        case ECONNREFUSED: return Code::kConnRefused;
        case ECONNRESET: return Code::kConnReset;
        case EPIPE: return Code::kBrokenPipe;
        case EADDRINUSE: return Code::kAddrInUse;
        case EADDRNOTAVAIL: return Code::kAddrNotAvail;
        case ENETUNREACH: return Code::kNetUnreach;
        case EHOSTUNREACH: return Code::kHostUnreach;
        default: return Code::kError;
    }
}
}
}

#endif
