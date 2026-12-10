#include "comm_error.h"

#include <cerrno>

#if defined(COMM_OS_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#endif

namespace comm
{
ErrorCode MapErrno(int32 err_no)
{
    switch (err_no)
    {
        case 0: return ErrorCode::kOk;
        case ENOSYS:
        case ENOTSUP:
#if EOPNOTSUPP != ENOTSUP
        case EOPNOTSUPP:
#endif
            return ErrorCode::kNotSupported;
        case ETIMEDOUT: return ErrorCode::kTimedOut;
        case EINVAL: return ErrorCode::kInvalidArg;
        case EAGAIN:
#if EWOULDBLOCK != EAGAIN
        case EWOULDBLOCK:
#endif
            return ErrorCode::kWouldBlock;
        case EINTR: return ErrorCode::kInterrupted;
        case EACCES:
        case EPERM: return ErrorCode::kPermissionDenied;
        case ENOENT:
        case ESRCH: return ErrorCode::kNotFound;
        case EEXIST: return ErrorCode::kAlreadyExists;
        case EBUSY: return ErrorCode::kBusy;
        case ENOMEM: return ErrorCode::kOutOfMemory;
        case EIO: return ErrorCode::kIoError;
        case ECONNREFUSED: return ErrorCode::kConnRefused;
        case ECONNRESET: return ErrorCode::kConnReset;
        case EPIPE: return ErrorCode::kBrokenPipe;
        case ENAMETOOLONG: return ErrorCode::kNameTooLong;
#if ENOTEMPTY != EEXIST
        case ENOTEMPTY: return ErrorCode::kNotEmpty;
#endif
        case EISDIR: return ErrorCode::kIsDirectory;
        case ENOTDIR: return ErrorCode::kNotDirectory;
        case EADDRINUSE: return ErrorCode::kAddrInUse;
        case EADDRNOTAVAIL: return ErrorCode::kAddrNotAvail;
        case ENETUNREACH: return ErrorCode::kNetUnreach;
        case EHOSTUNREACH: return ErrorCode::kHostUnreach;
        case EOVERFLOW: return ErrorCode::kOverflow;
        default: return ErrorCode::kError;
    }
}

ErrorCode MapSystemError(int32 sys_err)
{
#if defined(COMM_OS_WINDOWS)
    switch (static_cast<DWORD>(sys_err))
    {
        case ERROR_SUCCESS: return ErrorCode::kOk;
        case ERROR_INVALID_FUNCTION:
        case ERROR_CALL_NOT_IMPLEMENTED:
        case ERROR_NOT_SUPPORTED: return ErrorCode::kNotSupported;
        case WAIT_TIMEOUT:
        case ERROR_SEM_TIMEOUT:
        case ERROR_TIMEOUT: return ErrorCode::kTimedOut;
        case ERROR_INVALID_PARAMETER:
        case ERROR_INVALID_NAME:
        case ERROR_NO_UNICODE_TRANSLATION: return ErrorCode::kInvalidArg;
        case ERROR_NO_DATA:
        case ERROR_IO_INCOMPLETE:
        case ERROR_IO_PENDING: return ErrorCode::kWouldBlock;
        case ERROR_OPERATION_ABORTED:
        case ERROR_CANCELLED: return ErrorCode::kInterrupted;
        case ERROR_ACCESS_DENIED:
        case ERROR_PRIVILEGE_NOT_HELD: return ErrorCode::kPermissionDenied;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_NOT_FOUND: return ErrorCode::kNotFound;
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS: return ErrorCode::kAlreadyExists;
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_BUSY: return ErrorCode::kBusy;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY: return ErrorCode::kOutOfMemory;
        case ERROR_CRC:
        case ERROR_READ_FAULT:
        case ERROR_WRITE_FAULT:
        case ERROR_IO_DEVICE: return ErrorCode::kIoError;
        case ERROR_CONNECTION_REFUSED: return ErrorCode::kConnRefused;
        case ERROR_NETNAME_DELETED: return ErrorCode::kConnReset;
        case ERROR_BROKEN_PIPE: return ErrorCode::kBrokenPipe;
        case ERROR_FILENAME_EXCED_RANGE: return ErrorCode::kNameTooLong;
        case ERROR_DIR_NOT_EMPTY: return ErrorCode::kNotEmpty;
        case ERROR_DIRECTORY: return ErrorCode::kNotDirectory;
        case ERROR_ADDRESS_ALREADY_ASSOCIATED: return ErrorCode::kAddrInUse;
        case ERROR_ADDRESS_NOT_ASSOCIATED: return ErrorCode::kAddrNotAvail;
        case ERROR_NETWORK_UNREACHABLE: return ErrorCode::kNetUnreach;
        case ERROR_HOST_UNREACHABLE: return ErrorCode::kHostUnreach;
        case ERROR_ARITHMETIC_OVERFLOW: return ErrorCode::kOverflow;
        default: return MapSocketError(sys_err);
    }
#else
    return MapErrno(sys_err);
#endif
}

ErrorCode MapSocketError(int32 sock_err)
{
#if defined(COMM_OS_WINDOWS)
    switch (sock_err)
    {
        case 0: return ErrorCode::kOk;
        case WSAEOPNOTSUPP:
        case WSAEPFNOSUPPORT:
        case WSAEAFNOSUPPORT:
        case WSAEPROTONOSUPPORT:
        case WSAESOCKTNOSUPPORT: return ErrorCode::kNotSupported;
        case WSAETIMEDOUT: return ErrorCode::kTimedOut;
        case WSAEINVAL:
        case WSAEFAULT: return ErrorCode::kInvalidArg;
        case WSAEWOULDBLOCK:
        case WSAEINPROGRESS:
        case WSAEALREADY: return ErrorCode::kWouldBlock;
        case WSAEINTR:
        case WSA_OPERATION_ABORTED: return ErrorCode::kInterrupted;
        case WSAEACCES: return ErrorCode::kPermissionDenied;
        case WSAHOST_NOT_FOUND:
        case WSANO_DATA: return ErrorCode::kNotFound;
        case WSAENOBUFS: return ErrorCode::kOutOfMemory;
        case WSAECONNREFUSED: return ErrorCode::kConnRefused;
        case WSAENETRESET:
        case WSAECONNABORTED:
        case WSAECONNRESET: return ErrorCode::kConnReset;
        case WSAESHUTDOWN: return ErrorCode::kBrokenPipe;
        case WSAENAMETOOLONG: return ErrorCode::kNameTooLong;
        case WSAENOTEMPTY: return ErrorCode::kNotEmpty;
        case WSAEADDRINUSE: return ErrorCode::kAddrInUse;
        case WSAEADDRNOTAVAIL: return ErrorCode::kAddrNotAvail;
        case WSAENETDOWN:
        case WSAENETUNREACH: return ErrorCode::kNetUnreach;
        case WSAEHOSTDOWN:
        case WSAEHOSTUNREACH: return ErrorCode::kHostUnreach;
        default: return ErrorCode::kError;
    }
#else
    return MapErrno(sock_err);
#endif
}

int32 RawSystemError()
{
#if defined(COMM_OS_WINDOWS)
    return static_cast<int32>(::GetLastError());
#else
    return errno;
#endif
}

int32 RawSocketError()
{
#if defined(COMM_OS_WINDOWS)
    return ::WSAGetLastError();
#else
    return errno;
#endif
}

ErrorCode LastSystemError()
{
    return MapSystemError(RawSystemError());
}

ErrorCode LastSocketError()
{
    return MapSocketError(RawSocketError());
}

const char* ErrorToString(ErrorCode code)
{
    switch (code)
    {
        case ErrorCode::kOk: return "Success";
        case ErrorCode::kError: return "Unspecified error";
        case ErrorCode::kNotSupported: return "Not supported";
        case ErrorCode::kTimedOut: return "Timed out";
        case ErrorCode::kInvalidArg: return "Invalid argument";
        case ErrorCode::kWouldBlock: return "Operation would block";
        case ErrorCode::kInterrupted: return "Interrupted";
        case ErrorCode::kPermissionDenied: return "Permission denied";
        case ErrorCode::kNotFound: return "Not found";
        case ErrorCode::kAlreadyExists: return "Already exists";
        case ErrorCode::kBusy: return "Resource busy";
        case ErrorCode::kOutOfMemory: return "Out of memory";
        case ErrorCode::kIoError: return "I/O error";
        case ErrorCode::kConnRefused: return "Connection refused";
        case ErrorCode::kConnReset: return "Connection reset";
        case ErrorCode::kBrokenPipe: return "Broken pipe";
        case ErrorCode::kNameTooLong: return "Name too long";
        case ErrorCode::kNotEmpty: return "Directory not empty";
        case ErrorCode::kIsDirectory: return "Is a directory";
        case ErrorCode::kNotDirectory: return "Not a directory";
        case ErrorCode::kAddrInUse: return "Address in use";
        case ErrorCode::kAddrNotAvail: return "Address not available";
        case ErrorCode::kNetUnreach: return "Network unreachable";
        case ErrorCode::kHostUnreach: return "Host unreachable";
        case ErrorCode::kOverflow: return "Value overflow";
        default: return "Unknown error code";
    }
}
}
