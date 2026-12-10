#ifndef COMM_SOCKET_WIN_H
#define COMM_SOCKET_WIN_H

#include <mutex>

#if defined(COMM_COMPILER_MSVC)
#pragma comment(lib, "ws2_32.lib")
#endif

#ifndef COMM_INVALID_SOCKET
#define COMM_INVALID_SOCKET INVALID_SOCKET
#endif

#define COMM_SHUT_RD SD_RECEIVE
#define COMM_SHUT_WR SD_SEND
#define COMM_SHUT_RDWR SD_BOTH

namespace comm
{
namespace socket_detail
{
typedef int SockLen;

inline int32 LastError()
{
    return ::WSAGetLastError();
}

inline void SetLastError(int32 error)
{
    ::WSASetLastError(error);
}

inline int32 InvalidArgument()
{
    SetLastError(WSAEINVAL);
    return RET_ERROR;
}

inline int32 TimedOut()
{
    SetLastError(WSAETIMEDOUT);
    return RET_ERROR;
}

inline bool Interrupted(int32 error)
{
    return error == WSAEINTR;
}

inline bool WouldBlock(int32 error)
{
    return error == WSAEWOULDBLOCK;
}

inline int32 Close(COMM_SOCK_T sock)
{
    return ::closesocket(sock);
}

inline COMM_SOCK_T LegacyHandle(int32 sock)
{
    return sock == -1 ? COMM_INVALID_SOCKET : static_cast<COMM_SOCK_T>(static_cast<uint32>(sock));
}

inline int32 SetNonBlock(COMM_SOCK_T sock, bool enabled)
{
    unsigned long mode = enabled ? 1UL : 0UL;
    return ::ioctlsocket(sock, static_cast<long>(FIONBIO), &mode);
}

inline bool ConnectPending(int32 error)
{
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEALREADY;
}

inline int32 WaitOnce(COMM_SOCK_T sock, bool write, int32 timeout_ms)
{
    fd_set ready;
    fd_set failed;
    FD_ZERO(&ready);
    FD_ZERO(&failed);
    FD_SET(sock, &ready);
    FD_SET(sock, &failed);
    timeval timeout = {};
    if (timeout_ms >= 0)
    {
        timeout.tv_sec = timeout_ms / 1000;
        timeout.tv_usec = (timeout_ms % 1000) * 1000;
    }
    return ::select(0, write ? nullptr : &ready, write ? &ready : nullptr,
                    &failed, timeout_ms >= 0 ? &timeout : nullptr);
}

inline int32 SetIoTimeout(COMM_SOCK_T sock, int option, uint32 timeout_ms)
{
    const DWORD value = timeout_ms;
    return ::setsockopt(sock, SOL_SOCKET, option, reinterpret_cast<const char*>(&value),
                        static_cast<SockLen>(sizeof(value)));
}

struct WinsockState
{
    std::mutex mutex;
    uint32 references = 0;
};

inline WinsockState& Winsock()
{
    static WinsockState state;
    return state;
}

inline int32 Startup()
{
    WinsockState& state = Winsock();
    const std::lock_guard<std::mutex> lock(state.mutex);
    if (state.references == UINT32_MAX)
    {
        SetLastError(WSAENOBUFS);
        return RET_ERROR;
    }
    if (state.references == 0)
    {
        WSADATA data;
        const int result = ::WSAStartup(MAKEWORD(2, 2), &data);
        if (result != 0)
        {
            SetLastError(result);
            return result;
        }
    }
    ++state.references;
    return RET_OK;
}

inline int32 Cleanup()
{
    WinsockState& state = Winsock();
    const std::lock_guard<std::mutex> lock(state.mutex);
    if (state.references == 0)
    {
        SetLastError(WSANOTINITIALISED);
        return RET_ERROR;
    }
    if (state.references == 1 && ::WSACleanup() != 0)
    {
        return RET_ERROR;
    }
    --state.references;
    return RET_OK;
}

inline comm::ErrorCode MapError(int32 error)
{
    typedef comm::ErrorCode Code;
    if (ConnectPending(error))
    {
        return Code::kWouldBlock;
    }
    switch (error)
    {
        case 0: return Code::kOk;
        case WSAEOPNOTSUPP:
        case WSAEPFNOSUPPORT:
        case WSAEAFNOSUPPORT:
        case WSAEPROTONOSUPPORT:
        case WSAESOCKTNOSUPPORT: return Code::kNotSupported;
        case WSAETIMEDOUT: return Code::kTimedOut;
        case WSAEINVAL:
        case WSAEFAULT: return Code::kInvalidArg;
        case WSAEINTR:
        case WSA_OPERATION_ABORTED: return Code::kInterrupted;
        case WSAEACCES: return Code::kPermissionDenied;
        case WSAHOST_NOT_FOUND:
        case WSANO_DATA: return Code::kNotFound;
        case WSAENOBUFS: return Code::kOutOfMemory;
        case WSAECONNREFUSED: return Code::kConnRefused;
        case WSAENETRESET:
        case WSAECONNABORTED:
        case WSAECONNRESET: return Code::kConnReset;
        case WSAESHUTDOWN: return Code::kBrokenPipe;
        case WSAENAMETOOLONG: return Code::kNameTooLong;
        case WSAEADDRINUSE: return Code::kAddrInUse;
        case WSAEADDRNOTAVAIL: return Code::kAddrNotAvail;
        case WSAENETDOWN:
        case WSAENETUNREACH: return Code::kNetUnreach;
        case WSAEHOSTDOWN:
        case WSAEHOSTUNREACH: return Code::kHostUnreach;
        default: return Code::kError;
    }
}
}
}

#endif
