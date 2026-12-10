#ifndef COMM_ERROR_H
#define COMM_ERROR_H

#include "comm_platform.h"

namespace comm
{
enum class ErrorCode : int32
{
    kOk = 0,
    kError = -1,
    kNotSupported = -2,
    kTimedOut = -3,
    kInvalidArg = -4,
    kWouldBlock = -5,
    kInterrupted = -6,
    kPermissionDenied = -7,
    kNotFound = -8,
    kAlreadyExists = -9,
    kBusy = -10,
    kOutOfMemory = -11,
    kIoError = -12,
    kConnRefused = -13,
    kConnReset = -14,
    kBrokenPipe = -15,
    kNameTooLong = -16,
    kNotEmpty = -17,
    kIsDirectory = -18,
    kNotDirectory = -19,
    kAddrInUse = -20,
    kAddrNotAvail = -21,
    kNetUnreach = -22,
    kHostUnreach = -23,
    kOverflow = -24
};

ErrorCode MapErrno(int32 err_no);
ErrorCode MapSystemError(int32 sys_err);
ErrorCode MapSocketError(int32 sock_err);

// Read the thread's native error immediately after a failed call.
ErrorCode LastSystemError();
ErrorCode LastSocketError();
int32 RawSystemError();
int32 RawSocketError();

const char* ErrorToString(ErrorCode code);

inline void SetError(ErrorCode* out_err, ErrorCode code)
{
    if (out_err != nullptr)
    {
        *out_err = code;
    }
}
}

#endif
