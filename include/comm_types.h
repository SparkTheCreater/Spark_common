#ifndef __COMM_TYPES_H__
#define __COMM_TYPES_H__

/**
 * @details std c++，compatible for linux\aarch64\windows\android\ios\rust
 */
#include "comm_platform.h"
#include <mutex>

#if defined(COMM_OS_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#ifndef CALLBACK
#define CALLBACK __stdcall
#endif
#ifdef  RTSPCLIENT_EXPORTS
#define RTSPCLIENT_API extern "C" __declspec(dllexport)
#else
#define RTSPCLIENT_API extern "C" __declspec(dllimport)
#endif
#else
#include <sys/socket.h>
#include <netinet/in.h>

#if defined(__linux__)
#define RTSPCLIENT_API extern "C"
#else
#define RTSPCLIENT_API
#endif
#ifndef CALLBACK
#define CALLBACK
#endif
#endif

#if defined(COMM_OS_WINDOWS)
typedef SOCKET COMM_SOCK_T;
#else
typedef int COMM_SOCK_T;
#endif
typedef sockaddr_in6 sockaddr_in6_comm;



/**
 * struct COMM_ADDR_T
 */
typedef struct COMM_ADDR_T
{
	union
	{
		sockaddr_in sin4;	/**< IPV4 ַ*/
#if defined(OS_SUPPORT_IPV6)
		sockaddr_in6_comm sin6;	/**< IPV6 ַ*/
#endif
	}SA;
}COMM_ADDR_T;

typedef struct COMM_ADDR_EXP_T
{
	int32 iAf;				/**< ַ AF_INETAF_INET6*/
	union
	{
		uint32 nAddr4;		/**< IPV4εַ (ֽ)*/
		uint8 nAddr6[16];	/**< IPV6εַ (ֽ)*/
	}ADDR;
	uint16 nPort;			/**< ˿ں(ֽ)*/
	uint16 nReserved;		/**< */
}COMM_ADDR_EXP_T;

#define COMM_AF_INET		AF_INET
#if defined(OS_SUPPORT_IPV6)
#define COMM_AF_INET6	AF_INET6
#endif


#endif
