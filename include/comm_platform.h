#ifndef COMM_PLATFORM_H
#define COMM_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define COMM_OS_WINDOWS 1
#elif defined(__ANDROID__) || defined(ANDROID)
#define COMM_OS_ANDROID 1
#define COMM_OS_POSIX 1
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#define COMM_OS_APPLE 1
#define COMM_OS_POSIX 1
#if TARGET_OS_IPHONE
#define COMM_OS_IOS 1
#elif TARGET_OS_MAC
#define COMM_OS_MACOS 1
#else
#error Unsupported Apple platform
#endif
#elif defined(__linux__)
#define COMM_OS_LINUX 1
#define COMM_OS_POSIX 1
#else
#error Unsupported operating system
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define COMM_ARCH_X64 1
#elif defined(__i386__) || defined(_M_IX86)
#define COMM_ARCH_X86 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define COMM_ARCH_ARM64 1
#elif defined(__arm__) || defined(_M_ARM)
#define COMM_ARCH_ARM 1
#else
#error Unsupported architecture
#endif

#if defined(__clang__)
#define COMM_COMPILER_CLANG 1
#elif defined(_MSC_VER)
#define COMM_COMPILER_MSVC 1
#elif defined(__GNUC__)
#define COMM_COMPILER_GCC 1
#else
#error Unsupported compiler
#endif

#define COMM_UNUSED(x) ((void)(x))

#if defined(COMM_OS_WINDOWS) && !defined(OS_WINDOWS)
#define OS_WINDOWS 1
#endif
#if defined(COMM_OS_POSIX) && !defined(OS_POSIX)
#define OS_POSIX 1
#endif
#if defined(COMM_OS_APPLE) && !defined(OS_APPLE)
#define OS_APPLE 1
#endif
#if defined(COMM_OS_MACOS) && !defined(OS_MAC)
#define OS_MAC 1
#endif
#if defined(COMM_OS_IOS) && !defined(OS_IPHONE)
#define OS_IPHONE 1
#endif
#if defined(COMM_OS_ANDROID) && !defined(OS_ANDROID)
#define OS_ANDROID 1
#endif

// Use COMM_DISABLE_IPV6 to also disable legacy #if defined(OS_SUPPORT_IPV6) branches.
#if defined(COMM_DISABLE_IPV6)
#undef COMM_SUPPORT_IPV6
#undef OS_SUPPORT_IPV6
#else
#ifndef COMM_SUPPORT_IPV6
#ifdef OS_SUPPORT_IPV6
#define COMM_SUPPORT_IPV6 OS_SUPPORT_IPV6
#else
#define COMM_SUPPORT_IPV6 1
#endif
#endif
#ifndef OS_SUPPORT_IPV6
#define OS_SUPPORT_IPV6 COMM_SUPPORT_IPV6
#endif
#endif

typedef int8_t int8;
typedef uint8_t uint8;
typedef int16_t int16;
typedef uint16_t uint16;
typedef int32_t int32;
typedef uint32_t uint32;
typedef int64_t int64;
typedef uint64_t uint64;

#ifdef __cplusplus
const int32 RET_OK = 0;
const int32 RET_ERROR = -1;
#else
static const int32 RET_OK = 0;
static const int32 RET_ERROR = -1;
#endif

#ifndef COMM_OK
#define COMM_OK 0
#endif
#ifndef COMM_ERROR
#define COMM_ERROR (-1)
#endif
#ifndef COMM_NOSUPPORT
#define COMM_NOSUPPORT (-2)
#endif
#ifndef COMM_TIMEOUT
#define COMM_TIMEOUT 0
#endif
#ifndef COMM_FOREVER
#define COMM_FOREVER (-1)
#endif
#ifndef INFINITE
#if defined(COMM_OS_WINDOWS)
// Match the Windows SDK replacement tokens even when its header is included later.
#define INFINITE 0xFFFFFFFF
#else
#define INFINITE 0xFFFFFFFFU
#endif
#endif

#endif
