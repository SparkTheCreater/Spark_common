#ifndef __OS_CONFIG_H__
#define __OS_CONFIG_H__

#include "comm_platform.h"

#define COMM_OS_NOT_SUPPORT "OS Not Implement Yet."

#if defined(__cplusplus) && !defined(CXXCOMPILE)
#define CXXCOMPILE 1
#endif

#if defined(COMM_OS_WINDOWS)

#if defined(_MSC_VER)
#if _MSC_VER >= 1600
#define MSVC_2010
#elif _MSC_VER >= 1500
#define MSVC_2008
#elif _MSC_VER >= 1400
#define MSVC_2005
#else
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0500
#endif
#if _MSC_VER >= 1310
#define MSVC_2003
#else
#define MSVC_98
#endif
#endif
#endif

#if defined(_WIN32_WCE) && !defined(OS_WINCE)
#define OS_WINCE 1
#endif
#if defined(_WIN64) && !defined(OS_WINDOWS64)
#define OS_WINDOWS64 1
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <mswsock.h>

#ifndef CALLBACK
#define CALLBACK __stdcall
#endif

#if defined(HPR_EXPORTS)
#define HPR_DECLARE extern "C" __declspec(dllexport)
#define HPR_DECLARE_CLASS __declspec(dllexport)
#define HPR_DECLARE_CXX __declspec(dllexport)
#else
#define HPR_DECLARE extern "C" __declspec(dllimport)
#define HPR_DECLARE_CLASS __declspec(dllimport)
#define HPR_DECLARE_CXX __declspec(dllimport)
#endif

#else

#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/types.h>
#include <netdb.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <net/if.h>

#if defined(COMM_OS_APPLE) || defined(COMM_OS_ANDROID) || defined(__SYMBIAN32__)
#include <sys/stat.h>
#endif
#if defined(COMM_OS_APPLE)
#include <sys/sockio.h>
#endif

#ifndef WAIT_TIMEOUT
#define WAIT_TIMEOUT 258
#endif
#if defined(__LP64__) && !defined(OS_POSIX64)
#define OS_POSIX64 1
#endif
#if defined(__SYMBIAN32__) && !defined(OS_S60)
#define OS_S60 1
#endif
#if defined(__linux__) && (defined(COMM_ARCH_ARM) || defined(__ARMEL__)) && !defined(OS_ARMLINUX)
#define OS_ARMLINUX 1
#endif

#define HPR_DECLARE extern "C"
#define HPR_DECLARE_CLASS
#define HPR_DECLARE_CXX

#ifndef CALLBACK
#define CALLBACK
#endif

#endif

#ifndef HPR_INFINITE
#define HPR_INFINITE INFINITE
#endif

#endif
