/*! 
	\file comm_socket.h
	\brief comm Socket Manager.
*/

#ifndef __COMM_SOCKET_H__
#define __COMM_SOCKET_H__

#include "comm_types.h"
#include "comm_select.h"

#if defined(_WIN32)
	#include <winsock2.h>
	#include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#else
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <netinet/in.h>
	#include <netinet/tcp.h>
	#include <arpa/inet.h>
	#include <unistd.h>
	#include <fcntl.h>
	#include <errno.h>
	#include <netdb.h>
    #include <string.h>
#endif

class Socket
{
public:
    static int32 Create(int32 af, int32 type, int32 protocol)
    {
        return (int32)socket(af, type, protocol);
    }

    static int32 Close(int32 sock, bool bLinger = false)
    {
        if (bLinger) {
            LingerOn(sock, 0);
        }
#if defined(_WIN32)
        return closesocket(sock);
#else
        return close(sock);
#endif
    }

    static int32 Bind(int32 sock, const struct sockaddr* addr, int32 addrlen)
    {
        return bind(sock, addr, (socklen_t)addrlen);
    }

    static int32 Listen(int32 sock, int32 backlog)
    {
        return listen(sock, backlog);
    }

    static int32 Accept(int32 sock, struct sockaddr* addr, int32* addrlen)
    {
        return (int32)accept(sock, addr, (socklen_t*)addrlen);
    }

    static int32 Connect(int32 sock, const struct sockaddr* addr, int32 addrlen)
    {
        return connect(sock, addr, (socklen_t)addrlen);
    }

    static int32 Send(int32 sock, const void* buf, int32 len, int32 flags)
    {
        return (int32)send(sock, (const char*)buf, len, flags);
    }

    static int32 Recv(int32 sock, void* buf, int32 len, int32 flags)
    {
        return (int32)recv(sock, (char*)buf, len, flags);
    }

    static int32 SendTo(int32 sock, const void* buf, int32 len, int32 flags, const struct sockaddr* dest_addr, int32 addrlen)
    {
        return (int32)sendto(sock, (const char*)buf, len, flags, dest_addr, (socklen_t)addrlen);
    }

    static int32 RecvFrom(int32 sock, void* buf, int32 len, int32 flags, struct sockaddr* src_addr, int32* addrlen)
    {
        return (int32)recvfrom(sock, (char*)buf, len, flags, src_addr, (socklen_t*)addrlen);
    }

    static int32 Setsockopt(int32 sock, int32 level, int32 optname, const void* optval, int32 optlen)
    {
        return setsockopt(sock, level, optname, (const char*)optval, (socklen_t)optlen);
    }

    static int32 Getsockopt(int32 sock, int32 level, int32 optname, void* optval, int32* optlen)
    {
        return getsockopt(sock, level, optname, (char*)optval, (socklen_t*)optlen);
    }

    static int32 GetSockName(int32 sock, struct sockaddr* addr, int32* addrlen)
    {
        return getsockname(sock, addr, (socklen_t*)addrlen);
    }

    static int32 GetPeerName(int32 sock, struct sockaddr* addr, int32* addrlen)
    {
        return getpeername(sock, addr, (socklen_t*)addrlen);
    }

    static int32 SetNonBlock(int32 sock, bool bNonBlock)
    {
#if defined(_WIN32)
        u_long mode = bNonBlock ? 1 : 0;
        return ioctlsocket(sock, FIONBIO, &mode);
#else
        int flags = fcntl(sock, F_GETFL, 0);
        if (flags == -1) return -1;
        if (bNonBlock)
            flags |= O_NONBLOCK;
        else
            flags &= ~O_NONBLOCK;
        return fcntl(sock, F_SETFL, flags);
#endif
    }

    static int32 SetNoDelay(int32 sock, bool bNoDelay)
    {
        int opt = bNoDelay ? 1 : 0;
        return Setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));
    }

    static int32 SetSendBufSize(int32 sock, int32 size)
    {
        return Setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
    }

    static int32 SetRecvBufSize(int32 sock, int32 size)
    {
        return Setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
    }

    static int32 SetBuffSize(int32 sock, int32 rcv_size, int32 snd_size)
    {
        int32 ret = SetRecvBufSize(sock, rcv_size);
        if (ret != 0) return ret;
        return SetSendBufSize(sock, snd_size);
    }

    static int32 SetReuseAddr(int32 sock, bool bReuse)
    {
        int opt = bReuse ? 1 : 0;
        return Setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    }

    static int32 LingerOn(int32 sock, int32 timeout)
    {
        struct linger l;
        l.l_onoff = 1;
        l.l_linger = (u_short)timeout;
        return Setsockopt(sock, SOL_SOCKET, SO_LINGER, &l, sizeof(l));
    }

    static int32 MakeAddrByString(int32 af, const char* ip, uint16 port, void* pAddr)
    {
        if (pAddr == nullptr) return -1;

        if (af == AF_INET) {
            struct sockaddr_in* addr4 = (struct sockaddr_in*)pAddr;
            memset(addr4, 0, sizeof(struct sockaddr_in));
            addr4->sin_family = AF_INET;
            addr4->sin_port = htons(port);
            if (ip == nullptr || strlen(ip) == 0) {
                addr4->sin_addr.s_addr = htonl(INADDR_ANY);
            } else {
                if (inet_pton(AF_INET, ip, &addr4->sin_addr) <= 0) return -1;
            }
        }
        else if (af == AF_INET6) {
            struct sockaddr_in6* addr6 = (struct sockaddr_in6*)pAddr;
            memset(addr6, 0, sizeof(struct sockaddr_in6));
            addr6->sin6_family = AF_INET6;
            addr6->sin6_port = htons(port);
             if (ip == nullptr || strlen(ip) == 0) {
                addr6->sin6_addr = in6addr_any;
            } else {
                if (inet_pton(AF_INET6, ip, &addr6->sin6_addr) <= 0) return -1;
            }
        }
        else {
            return -1;
        }
        return 0;
    }

    static int32 ConnectWithTimeout(int32 sock, const struct sockaddr* addr, int32 addrlen, int32 timeout_ms)
    {
        SetNonBlock(sock, true);
        int32 ret = connect(sock, addr, (socklen_t)addrlen);
        if (ret == 0) {
            SetNonBlock(sock, false);
            return 0;
        }

        int error = GetLastError();
        bool in_progress = false;
#if defined(_WIN32)
        if (error == WSAEWOULDBLOCK) in_progress = true;
#else
        if (error == EINPROGRESS) in_progress = true;
#endif

        if (in_progress) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(sock, &set);
            struct timeval tv;
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            
            // On Linux, use Select wrapper if available or system select. 
            // Using system select here for simplicity or include comm_select.h
            // Since we included comm_select.h, let's use Select::SelectEx? 
            // Select::SelectEx handles EINTR.
            ret = Select::SelectEx(sock + 1, NULL, &set, NULL, &tv);
            
            if (ret > 0) {
                int so_error = 0;
                socklen_t len = sizeof(so_error);
                if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&so_error, &len) == 0) {
                    if (so_error == 0) ret = 0;
                    else ret = -1;
                } else {
                    ret = -1;
                }
            } else {
                ret = -1;
            }
        } else {
            ret = -1;
        }
        SetNonBlock(sock, false);
        return ret;
    }

    static int32 Sendn(int32 sock, const void* buf, int32 len, int32 timeout_ms = 0)
    {
        const char* p = (const char*)buf;
        int32 remaining = len;
        while (remaining > 0) {
            if (timeout_ms > 0) {
                fd_set wset;
                FD_ZERO(&wset);
                FD_SET(sock, &wset);
                struct timeval tv;
                tv.tv_sec = timeout_ms / 1000;
                tv.tv_usec = (timeout_ms % 1000) * 1000;
                int32 ret = Select::SelectEx(sock + 1, NULL, &wset, NULL, &tv);
                if (ret <= 0) return -1;
            }

            int32 sent = send(sock, p, remaining, 0);
            if (sent <= 0) {
                return -1;
            }
            p += sent;
            remaining -= sent;
        }
        return len;
    }

    static int32 SetMultiCastTTL(int32 sock, int32 ttl)
    {
        int ret = -1;
#if defined(_WIN32)
        DWORD dttl = ttl;
        ret = setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, (const char*)&dttl, sizeof(dttl));
#else
        unsigned char cttl = (unsigned char)ttl;
        ret = setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &cttl, sizeof(cttl));
#endif
        return (ret == 0) ? RET_OK : RET_ERROR;
    }

    static int32 JoinMultiCastGroup(int32 sock, COMM_ADDR_T* pLocalAddr, COMM_ADDR_T* pGroupAddr)
    {
        if (!pGroupAddr) return RET_ERROR;

        if (pGroupAddr->SA.sin4.sin_family == AF_INET)
        {
            struct ip_mreq mreq;
            mreq.imr_multiaddr.s_addr = pGroupAddr->SA.sin4.sin_addr.s_addr;
            if (pLocalAddr)
                mreq.imr_interface.s_addr = pLocalAddr->SA.sin4.sin_addr.s_addr;
            else
                mreq.imr_interface.s_addr = htonl(INADDR_ANY);
            
            if (setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char*)&mreq, sizeof(mreq)) == 0)
                return RET_OK;
        }
#if defined(OS_SUPPORT_IPV6)
        else if (pGroupAddr->SA.sin6.sin6_family == AF_INET6)
        {
            struct ipv6_mreq mreq6;
            memcpy(&mreq6.ipv6mr_multiaddr, &pGroupAddr->SA.sin6.sin6_addr, sizeof(in6_addr));
            mreq6.ipv6mr_interface = 0; 
            if (setsockopt(sock, IPPROTO_IPV6, IPV6_JOIN_GROUP, (const char*)&mreq6, sizeof(mreq6)) == 0)
                return RET_OK;
        }
#endif
        return RET_ERROR;
    }

    // Initialize Winsock (only needed on Windows)
    static int32 Init()
    {
#if defined(_WIN32)
        WSADATA wsaData;
        return WSAStartup(MAKEWORD(2, 2), &wsaData);
#else
        return 0;
#endif
    }

    // Cleanup Winsock (only needed on Windows)
    static int32 Cleanup()
    {
#if defined(_WIN32)
        return WSACleanup();
#else
        return 0;
#endif
    }

    // Helper to get last error
    static int32 GetLastError()
    {
#if defined(_WIN32)
        return WSAGetLastError();
#else
        return errno;
#endif
    }
};

#endif
