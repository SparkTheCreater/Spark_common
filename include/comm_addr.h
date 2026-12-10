
/*! 
	\file comm_addr.h
	\brief comm Network Address Manager.
*/

#ifndef __COMM_ADDR_H__
#define __COMM_ADDR_H__

#include "comm_types.h"
#include "comm_netdb.h"

#if defined(_WIN32)
	#include <winsock2.h>
	#include <ws2tcpip.h>
#else
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <netinet/in.h>
	#include <arpa/inet.h>
    #include <string.h>
#endif

class CommAddr
{
public:
    static int32 GetAddrType(COMM_ADDR_T* pAddr)
    {
        if (pAddr == NULL) return -1;
        return pAddr->SA.sin4.sin_family;
    }

    static uint16 GetAddrPort(COMM_ADDR_T* pAddr)
    {
        if (pAddr == NULL) return 0;
        if (pAddr->SA.sin4.sin_family == AF_INET)
        {
            return COMM_Ntohs(pAddr->SA.sin4.sin_port);
        }
#if defined(OS_SUPPORT_IPV6)
        else if (pAddr->SA.sin6.sin6_family == AF_INET6)
        {
            return COMM_Ntohs(pAddr->SA.sin6.sin6_port);
        }
#endif
        return 0;
    }

    // Set port (host byte order)
    static int32 SetAddrPort(COMM_ADDR_T* pAddr, uint16 nPort)
    {
        if (pAddr == NULL) return RET_ERROR;
        if (pAddr->SA.sin4.sin_family == AF_INET)
        {
            pAddr->SA.sin4.sin_port = COMM_Htons(nPort);
            return RET_OK;
        }
#if defined(OS_SUPPORT_IPV6)
        else if (pAddr->SA.sin6.sin6_family == AF_INET6)
        {
            pAddr->SA.sin6.sin6_port = COMM_Htons(nPort);
            return RET_OK;
        }
#endif
        return RET_ERROR;
    }

    static int32 MakeAddrByString(int32 iAf, const char* pAddr, uint16 nPort, COMM_ADDR_T* pHprAddr)
    {
        if (pHprAddr == NULL) return RET_ERROR;
        memset(pHprAddr, 0, sizeof(COMM_ADDR_T));

        if (iAf == AF_INET)
        {
            pHprAddr->SA.sin4.sin_family = AF_INET;
            pHprAddr->SA.sin4.sin_port = COMM_Htons(nPort);
            if (pAddr == NULL || strlen(pAddr) == 0)
            {
                pHprAddr->SA.sin4.sin_addr.s_addr = COMM_Htonl(INADDR_ANY);
            }
            else
            {
                if (inet_pton(AF_INET, pAddr, &pHprAddr->SA.sin4.sin_addr) <= 0) return RET_ERROR;
            }
        }
#if defined(OS_SUPPORT_IPV6)
        else if (iAf == AF_INET6)
        {
            pHprAddr->SA.sin6.sin6_family = AF_INET6;
            pHprAddr->SA.sin6.sin6_port = COMM_Htons(nPort);
            if (pAddr == NULL || strlen(pAddr) == 0)
            {
                pHprAddr->SA.sin6.sin6_addr = in6addr_any;
            }
            else
            {
                if (inet_pton(AF_INET6, pAddr, &pHprAddr->SA.sin6.sin6_addr) <= 0) return RET_ERROR;
            }
        }
#endif
        else
        {
            return RET_ERROR;
        }
        return RET_OK;
    }

    static int32 MakeAddr4ByInt(uint32 nAddr, uint16 nPort, COMM_ADDR_T* pHprAddr)
    {
        if (pHprAddr == NULL) return RET_ERROR;
        memset(pHprAddr, 0, sizeof(COMM_ADDR_T));
        pHprAddr->SA.sin4.sin_family = AF_INET;
        pHprAddr->SA.sin4.sin_port = COMM_Htons(nPort);
        pHprAddr->SA.sin4.sin_addr.s_addr = COMM_Htonl(nAddr);
        return RET_OK;
    }

#if defined(OS_SUPPORT_IPV6)
    static int32 MakeAddr6ByInt(uint8 nAddr[16], uint16 nPort, COMM_ADDR_T* pHprAddr)
    {
        if (pHprAddr == NULL) return RET_ERROR;
        memset(pHprAddr, 0, sizeof(COMM_ADDR_T));
        pHprAddr->SA.sin6.sin6_family = AF_INET6;
        pHprAddr->SA.sin6.sin6_port = COMM_Htons(nPort);
        memcpy(pHprAddr->SA.sin6.sin6_addr.s6_addr, nAddr, 16);
        return RET_OK;
    }
#endif

    static int32 MakeAddr(void* pSockAddr, int32 iSockAddrLen, COMM_ADDR_T* pHprAddr)
    {
        if (pSockAddr == NULL || pHprAddr == NULL) return RET_ERROR;
        memset(pHprAddr, 0, sizeof(COMM_ADDR_T));
        
        struct sockaddr* sa = (struct sockaddr*)pSockAddr;
        if (sa->sa_family == AF_INET)
        {
            if (iSockAddrLen < (int32)sizeof(sockaddr_in)) return RET_ERROR;
            memcpy(&pHprAddr->SA.sin4, sa, sizeof(sockaddr_in));
        }
#if defined(OS_SUPPORT_IPV6)
        else if (sa->sa_family == AF_INET6)
        {
            if (iSockAddrLen < (int32)sizeof(sockaddr_in6_comm)) return RET_ERROR;
            memcpy(&pHprAddr->SA.sin6, sa, sizeof(sockaddr_in6_comm));
        }
#endif
        return RET_OK;
    }

    static const char* GetAddrString(COMM_ADDR_T* pHprAddr)
    {
        // Not thread safe, consistent with simple implementation requirement for now
        static char buf[64]; 
        memset(buf, 0, sizeof(buf));
        if (!pHprAddr) return NULL;

        if (pHprAddr->SA.sin4.sin_family == AF_INET)
        {
            return inet_ntop(AF_INET, &pHprAddr->SA.sin4.sin_addr, buf, sizeof(buf));
        }
#if defined(OS_SUPPORT_IPV6)
        else if (pHprAddr->SA.sin6.sin6_family == AF_INET6)
        {
            return inet_ntop(AF_INET6, &pHprAddr->SA.sin6.sin6_addr, buf, sizeof(buf));
        }
#endif
        return NULL;
    }

    static int32 GetAddr4Int(COMM_ADDR_T* pHprAddr, uint32* nAddr)
    {
        if (pHprAddr == NULL || nAddr == NULL) return RET_ERROR;
        if (pHprAddr->SA.sin4.sin_family != AF_INET) return RET_ERROR;
        *nAddr = COMM_Ntohl(pHprAddr->SA.sin4.sin_addr.s_addr);
        return RET_OK;
    }

#if defined(OS_SUPPORT_IPV6)
    static int32 GetAddr6Int(COMM_ADDR_T* pHprAddr, uint8 nAddr[16])
    {
        if (pHprAddr == NULL || nAddr == NULL) return RET_ERROR;
        if (pHprAddr->SA.sin6.sin6_family != AF_INET6) return RET_ERROR;
        memcpy(nAddr, pHprAddr->SA.sin6.sin6_addr.s6_addr, 16);
        return RET_OK;
    }
#endif

    static int32 GetAddrInfo(COMM_ADDR_T* pHprAddr, COMM_ADDR_EXP_T* pHprExp)
    {
        if (pHprAddr == NULL || pHprExp == NULL) return RET_ERROR;
        
        pHprExp->iAf = pHprAddr->SA.sin4.sin_family;
        pHprExp->nPort = GetAddrPort(pHprAddr);

        if (pHprExp->iAf == AF_INET)
        {
            pHprExp->ADDR.nAddr4 = pHprAddr->SA.sin4.sin_addr.s_addr; // Network Byte Order
        }
#if defined(OS_SUPPORT_IPV6)
        else if (pHprExp->iAf == AF_INET6)
        {
            memcpy(pHprExp->ADDR.nAddr6, pHprAddr->SA.sin6.sin6_addr.s6_addr, 16);
        }
#endif
        else
        {
            return RET_ERROR;
        }
        return RET_OK;
    }

    static int32 GetAddrBySockFd(COMM_SOCK_T iSockFd, COMM_ADDR_T* pHprLocal, COMM_ADDR_T* pRemote)
    {
        socklen_t len = sizeof(COMM_ADDR_T);
        if (pHprLocal)
        {
            memset(pHprLocal, 0, len);
            if (getsockname(iSockFd, (struct sockaddr*)&pHprLocal->SA, &len) != 0) return RET_ERROR;
        }
        
        if (pRemote)
        {
            len = sizeof(COMM_ADDR_T);
            memset(pRemote, 0, len);
            if (getpeername(iSockFd, (struct sockaddr*)&pRemote->SA, &len) != 0) return RET_ERROR;
        }
        return RET_OK;
    }

    static int32 InetPton(const char* pSrc, void* pDst)
    {
        if (inet_pton(AF_INET, pSrc, pDst) == 1) return RET_OK;
#if defined(OS_SUPPORT_IPV6)
        if (inet_pton(AF_INET6, pSrc, pDst) == 1) return RET_OK;
#endif
        return RET_ERROR;
    }

    static const char* InetNtop(int32 iAf, const unsigned char* pSrc, char* pDst, int iCnt)
    {
        return inet_ntop(iAf, pSrc, pDst, iCnt);
    }
};

#endif
