#if !defined(COMM_DISABLE_IPV6) && !defined(COMM_SUPPORT_IPV6) && !defined(OS_SUPPORT_IPV6)
#define COMM_TEST_DEFAULT_IPV6
#endif

#include "comm_platform.h"
#include "comm_error.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error Lightweight public headers must not include Windows or Winsock headers
#endif

#if (defined(COMM_OS_WINDOWS) + defined(COMM_OS_LINUX) + defined(COMM_OS_ANDROID) + \
     defined(COMM_OS_APPLE)) != 1
#error Exactly one operating system must be selected
#endif
#if (defined(COMM_ARCH_X64) + defined(COMM_ARCH_X86) + defined(COMM_ARCH_ARM64) + \
     defined(COMM_ARCH_ARM)) != 1
#error Exactly one architecture must be selected
#endif
#if (defined(COMM_COMPILER_MSVC) + defined(COMM_COMPILER_GCC) + defined(COMM_COMPILER_CLANG)) != 1
#error Exactly one compiler must be selected
#endif
#if (defined(__clang__) && !defined(COMM_COMPILER_CLANG)) || \
    (!defined(__clang__) && defined(_MSC_VER) && !defined(COMM_COMPILER_MSVC)) || \
    (!defined(__clang__) && !defined(_MSC_VER) && defined(__GNUC__) && !defined(COMM_COMPILER_GCC))
#error Inconsistent compiler macros
#endif

#if defined(_WIN32)
#if !defined(COMM_OS_WINDOWS) || !defined(OS_WINDOWS) || defined(COMM_OS_POSIX)
#error Inconsistent Windows platform macros
#endif
#else
#if !defined(COMM_OS_POSIX) || !defined(OS_POSIX) || defined(OS_WINDOWS)
#error Inconsistent POSIX platform macros
#endif
#if defined(__linux__) && !defined(__ANDROID__) && !defined(ANDROID) && !defined(COMM_OS_LINUX)
#error Linux platform macro is missing
#endif
#if defined(COMM_OS_APPLE) && (defined(COMM_OS_MACOS) + defined(COMM_OS_IOS)) != 1
#error Exactly one Apple platform must be selected
#endif
#endif

#include "comm_config.h"
#include "comm_base.h"
#include "comm_types.h"
#include "win/win_utf8.h"
#include "test_framework.h"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(COMM_OS_POSIX)
#include <unistd.h>
#endif

static_assert(sizeof(int8) == 1 && sizeof(uint8) == 1, "8-bit aliases");
static_assert(sizeof(int16) == 2 && sizeof(uint16) == 2, "16-bit aliases");
static_assert(sizeof(int32) == 4 && sizeof(uint32) == 4, "32-bit aliases");
static_assert(sizeof(int64) == 8 && sizeof(uint64) == 8, "64-bit aliases");

using comm::ErrorCode;

COMM_TEST(platform_constants)
{
    COMM_EXPECT_EQ(RET_OK, COMM_OK);
    COMM_EXPECT_EQ(RET_ERROR, COMM_ERROR);
    COMM_EXPECT_EQ(COMM_NOSUPPORT, -2);
    COMM_EXPECT_EQ(COMM_TIMEOUT, 0);
    COMM_EXPECT_EQ(COMM_FOREVER, -1);
    COMM_EXPECT_EQ(HPR_INFINITE, 0xFFFFFFFFU);
#if defined(COMM_ARCH_X64) || defined(COMM_ARCH_ARM64)
    COMM_EXPECT_EQ(sizeof(void*), sizeof(uint64));
#else
    COMM_EXPECT_EQ(sizeof(void*), sizeof(uint32));
#endif
#if defined(COMM_TEST_DEFAULT_IPV6)
    COMM_EXPECT_EQ(COMM_SUPPORT_IPV6, 1);
    COMM_EXPECT_EQ(OS_SUPPORT_IPV6, 1);
#endif
#if defined(OS_SUPPORT_IPV6)
    COMM_ADDR_T address = {};
    address.SA.sin6.sin6_family = COMM_AF_INET6;
    COMM_EXPECT_EQ(address.SA.sin6.sin6_family, AF_INET6);
#elif defined(COMM_SUPPORT_IPV6) || defined(COMM_AF_INET6)
#error Inconsistent disabled IPv6 macros
#endif
}

COMM_TEST(errno_mapping)
{
    struct Mapping
    {
        int32 native;
        ErrorCode portable;
    };
    const Mapping mappings[] = {
        {0, ErrorCode::kOk},
        {ENOSYS, ErrorCode::kNotSupported},
        {ENOTSUP, ErrorCode::kNotSupported},
        {EOPNOTSUPP, ErrorCode::kNotSupported},
        {ETIMEDOUT, ErrorCode::kTimedOut},
        {EINVAL, ErrorCode::kInvalidArg},
        {EAGAIN, ErrorCode::kWouldBlock},
        {EWOULDBLOCK, ErrorCode::kWouldBlock},
        {EINTR, ErrorCode::kInterrupted},
        {EACCES, ErrorCode::kPermissionDenied},
        {ENOENT, ErrorCode::kNotFound},
        {EEXIST, ErrorCode::kAlreadyExists},
        {EBUSY, ErrorCode::kBusy},
        {ENOMEM, ErrorCode::kOutOfMemory},
        {EIO, ErrorCode::kIoError},
        {ECONNREFUSED, ErrorCode::kConnRefused},
        {ECONNRESET, ErrorCode::kConnReset},
        {EPIPE, ErrorCode::kBrokenPipe},
        {ENAMETOOLONG, ErrorCode::kNameTooLong},
#if ENOTEMPTY != EEXIST
        {ENOTEMPTY, ErrorCode::kNotEmpty},
#endif
        {EISDIR, ErrorCode::kIsDirectory},
        {ENOTDIR, ErrorCode::kNotDirectory},
        {EADDRINUSE, ErrorCode::kAddrInUse},
        {EADDRNOTAVAIL, ErrorCode::kAddrNotAvail},
        {ENETUNREACH, ErrorCode::kNetUnreach},
        {EHOSTUNREACH, ErrorCode::kHostUnreach},
        {EOVERFLOW, ErrorCode::kOverflow},
        {INT_MAX, ErrorCode::kError}
    };
    for (const Mapping& mapping : mappings)
    {
        COMM_EXPECT_EQ(comm::MapErrno(mapping.native), mapping.portable);
#if defined(COMM_OS_POSIX)
        COMM_EXPECT_EQ(comm::MapSystemError(mapping.native), mapping.portable);
        COMM_EXPECT_EQ(comm::MapSocketError(mapping.native), mapping.portable);
#endif
    }

#if defined(COMM_OS_WINDOWS)
    COMM_EXPECT_EQ(comm::MapSystemError(ERROR_SUCCESS), ErrorCode::kOk);
    COMM_EXPECT_EQ(comm::MapSystemError(ERROR_FILE_NOT_FOUND), ErrorCode::kNotFound);
    COMM_EXPECT_EQ(comm::MapSystemError(ERROR_NO_UNICODE_TRANSLATION), ErrorCode::kInvalidArg);
    COMM_EXPECT_EQ(comm::MapSystemError(ERROR_ARITHMETIC_OVERFLOW), ErrorCode::kOverflow);
    COMM_EXPECT_EQ(comm::MapSystemError(WSAECONNRESET), ErrorCode::kConnReset);
    COMM_EXPECT_EQ(comm::MapSystemError(INT_MAX), ErrorCode::kError);
    COMM_EXPECT_EQ(comm::MapSocketError(0), ErrorCode::kOk);
    COMM_EXPECT_EQ(comm::MapSocketError(WSAEWOULDBLOCK), ErrorCode::kWouldBlock);
    COMM_EXPECT_EQ(comm::MapSocketError(WSAEADDRINUSE), ErrorCode::kAddrInUse);
    COMM_EXPECT_EQ(comm::MapSocketError(INT_MAX), ErrorCode::kError);
#endif
}

COMM_TEST(last_native_errors)
{
#if defined(COMM_OS_WINDOWS)
    wchar_t temporary_path[MAX_PATH] = {};
    wchar_t missing_path[MAX_PATH] = {};
    const DWORD path_length = GetTempPathW(MAX_PATH, temporary_path);
    COMM_ASSERT_TRUE(path_length > 0 && path_length < static_cast<DWORD>(MAX_PATH));
    COMM_ASSERT_TRUE(GetTempFileNameW(temporary_path, L"sc", 0, missing_path) != 0);
    COMM_ASSERT_TRUE(DeleteFileW(missing_path) != 0);
    const HANDLE file = CreateFileW(missing_path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const int32 raw_error = comm::RawSystemError();
    const ErrorCode error = comm::LastSystemError();
    COMM_EXPECT_EQ(file, INVALID_HANDLE_VALUE);
    if (file != INVALID_HANDLE_VALUE)
    {
        COMM_EXPECT_TRUE(CloseHandle(file) != 0);
    }
    COMM_EXPECT_EQ(raw_error, static_cast<int32>(ERROR_FILE_NOT_FOUND));

    WSASetLastError(WSAEWOULDBLOCK);
    const int32 raw_socket_error = comm::RawSocketError();
    const ErrorCode socket_error = comm::LastSocketError();
    COMM_EXPECT_EQ(raw_socket_error, WSAEWOULDBLOCK);
#else
    char directory[] = "comm-error-XXXXXX";
    COMM_ASSERT_TRUE(mkdtemp(directory) != nullptr);
    const std::string missing_path = std::string(directory) + "/missing";
    std::FILE* file = std::fopen(missing_path.c_str(), "rb");
    const int32 raw_error = comm::RawSystemError();
    const ErrorCode error = comm::LastSystemError();
    COMM_EXPECT_EQ(file, nullptr);
    if (file != nullptr)
    {
        COMM_EXPECT_EQ(std::fclose(file), 0);
    }
    COMM_EXPECT_EQ(rmdir(directory), 0);
    COMM_EXPECT_EQ(raw_error, ENOENT);

    errno = EAGAIN;
    const int32 raw_socket_error = comm::RawSocketError();
    const ErrorCode socket_error = comm::LastSocketError();
    COMM_EXPECT_EQ(raw_socket_error, EAGAIN);
#endif
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_EQ(socket_error, ErrorCode::kWouldBlock);
}

COMM_TEST(error_strings_and_optional_output)
{
    for (int32 code = static_cast<int32>(ErrorCode::kOk);
         code >= static_cast<int32>(ErrorCode::kOverflow); --code)
    {
        const char* text = comm::ErrorToString(static_cast<ErrorCode>(code));
        COMM_ASSERT_TRUE(text != nullptr);
        COMM_EXPECT_NE(text[0], '\0');
        COMM_EXPECT_FALSE(comm_test::StringsEqual(text, "Unknown error code"));
    }
    COMM_EXPECT_STREQ(comm::ErrorToString(static_cast<ErrorCode>(INT_MAX)), "Unknown error code");
    ErrorCode error = ErrorCode::kError;
    comm::SetError(nullptr, ErrorCode::kOk);
    comm::SetError(&error, ErrorCode::kOk);
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
}

#if defined(COMM_OS_WINDOWS)
COMM_TEST(win_utf8_conversion)
{
    using comm::win_detail::Utf8ToWide;
    using comm::win_detail::WideToUtf8;

    std::wstring wide = L"unchanged";
    std::string utf8 = "unchanged";
    ErrorCode error = ErrorCode::kOk;

    COMM_EXPECT_FALSE(Utf8ToWide(nullptr, wide, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_EQ(wide, L"unchanged");
    COMM_EXPECT_FALSE(WideToUtf8(nullptr, utf8, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_EQ(utf8, "unchanged");

    COMM_EXPECT_FALSE(Utf8ToWide("\xC0\xAF", wide, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_EQ(wide, L"unchanged");
    COMM_EXPECT_FALSE(WideToUtf8(L"\xD800", utf8, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_EQ(utf8, "unchanged");

    COMM_EXPECT_TRUE(Utf8ToWide("", wide, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_TRUE(wide.empty());
    COMM_EXPECT_TRUE(WideToUtf8(L"", utf8));
    COMM_EXPECT_TRUE(utf8.empty());

    const std::string embedded("A\0\xF0\x9F\x98\x80", 6);
    COMM_ASSERT_TRUE(Utf8ToWide(embedded, wide, &error));
    COMM_EXPECT_EQ(wide, std::wstring(L"A\0\xD83D\xDE00", 4));
    COMM_ASSERT_TRUE(WideToUtf8(wide, utf8, &error));
    COMM_EXPECT_EQ(utf8, embedded);
}
#endif

int main()
{
    return COMM_RUN_ALL_TESTS();
}
