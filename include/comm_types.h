#ifndef __COMM_TYPES_H__
#define __COMM_TYPES_H__

/**
 * @details std c++，compatible for linux\aarch64\windows\android\ios\rust
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <mutex>

#if defined(_WIN32)
#ifndef CALLBACK
#define CALLBACK __stdcall
#endif
#ifdef  RTSPCLIENT_EXPORTS
#define RTSPCLIENT_API extern "C" __declspec(dllexport)
#else
#define RTSPCLIENT_API extern "C" __declspec(dllimport)
#endif
#elif defined (__linux__)
#define RTSPCLIENT_API extern "C"
#ifndef CALLBACK
#define CALLBACK 
#endif
#else 
#define RTSPCLIENT_API
#ifndef CALLBACK
#define CALLBACK 
#endif
#endif

#if defined(_WIN32)
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #ifndef OS_WINDOWS
        #define OS_WINDOWS
    #endif
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    #include <sys/socket.h>
    #include <netinet/in.h>
    #ifndef OS_POSIX
        #define OS_POSIX
    #endif
#endif

typedef int8_t    int8;
typedef uint8_t   uint8;
typedef int16_t   int16;
typedef uint16_t  uint16;
typedef int32_t   int32;
typedef uint32_t  uint32;
typedef int64_t   int64;
typedef uint64_t  uint64;

const int32 RET_OK = 0;
const int32 RET_ERROR = -1;
 
#define INFINITE 0xFFFFFFFF

#if defined(OS_WINDOWS)
	typedef SOCKET COMM_SOCK_T;
	#if (_MSC_VER < 1310)
		#ifndef s6_addr
			struct in6_addr {
				union {
					u_char Byte[16];
					u_short Word[8];
				} u;
			};
			#define in_addr6 in6_addr
			/*
			** Defines to match RFC 2553.
			*/
			#define _S6_un     u
			#define _S6_u8     Byte
			#define s6_addr    _S6_un._S6_u8
			/*
			** Defines for our implementation.
			*/
			#define s6_bytes   u.Byte
			#define s6_words   u.Word
		#endif

		typedef struct {
			short   sin6_family;        /* AF_INET6 */
			u_short sin6_port;          /* Transport level port number */
			u_long  sin6_flowinfo;      /* IPv6 flow information */
			struct in6_addr sin6_addr;  /* IPv6 address */
			u_long sin6_scope_id;       /* set of interfaces for a scope */
		}sockaddr_in6_comm;
	#else
		typedef sockaddr_in6 sockaddr_in6_comm;
	#endif
#elif defined(OS_POSIX)
	typedef int COMM_SOCK_T;
	typedef sockaddr_in6 sockaddr_in6_comm;
#else
	#error OS Not Implement Yet.
#endif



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
