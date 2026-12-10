
#ifndef __COMM_NETDB_H__
#define __COMM_NETDB_H__

#include "comm_types.h"
#include "comm_error.h"

#include <string>
#include <vector>

#if defined(_WIN32)
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <netdb.h>
#endif

#define COMM_MAX_ADAPTER_NAME_LEN 256
#define COMM_MAX_ADAPTER_ADDRESS_LEN 8
#define COMM_MAX_DESCRIPTION_LEN 128
#define COMM_MAX_IP_ADDRESS_LEN	16
#define COMM_MAX_NIC_NUM			16
#define COMM_DEF_ADAPTER_ADDRESS_LEN 6

/**
 *	IP地址结构
 */
struct COMM_IPADDR_STRING
{
    char szIPAddr[COMM_MAX_IP_ADDRESS_LEN];	//IP地址
    char szNetMask[COMM_MAX_IP_ADDRESS_LEN];	//掩码
};

/**
 * IP地址列表
 */
struct COMM_IPADDRESS
{
    COMM_IPADDRESS* pNext; //当前指针
    COMM_IPADDR_STRING struIpAddrString;//IP地址信息
};

/******************************************************************************
 * windows 下定义了 MIB_IF_TYPE_OTHER/ETHERNET/TOKEN_RING/FDDI/PPP/LOOPBACK/SLIP
 * 但windows 下获取网卡信息较全，包含了以下信息
 * 1、WINS Server(Windwos) 在windows 下作地址转换用的
 * 2、DHCP服务器地址及租用时间
 ******************************************************************************/
struct COMM_ADAPTER_INFO
{
    COMM_ADAPTER_INFO* pNext;						//当前指针
    int32 iIndex;								//网卡索引号（从0开始）
    char szAdapterName[COMM_MAX_ADAPTER_NAME_LEN+4];	//网卡名称
    char szDescription[COMM_MAX_DESCRIPTION_LEN+4];	//网卡描述
    uint32 nMacAddrLen;							//物理地址长度
    unsigned char szMacAddr[COMM_MAX_ADAPTER_ADDRESS_LEN];	//物理地址
    uint32 nType;								//网卡类型 (POSIX无效)
    uint32 nDhcpEnabled;						//是否启用DHCP(POSIX无效)
    COMM_IPADDRESS* pIpAddrList;						//IPv4地址列表
    COMM_IPADDRESS* pGatawayList;					//网关地址列表(POSIX无效)
    COMM_IPADDRESS* pDhcpServerList;					//DHCP服务器列表(POSIX无效)
    COMM_IPADDRESS* pIpAddrv6List;					//IPv6地址列表
};

struct COMM_ADDRESS_INFO
{
    int32              iFlags;
    int32              iFamily;
    int32              iSockType;
    int32              iProtocol;
    COMM_ADDR_T             Address;
    char                   *sCanonName;
    COMM_ADDRESS_INFO       *pNext;
};


// HPR_GetHostName declaration placeholder - implement if needed
// HPR_DECLARE int32 CALLBACK COMM_GetHostName(char* pName, int32 iNameLen);

// HPR_GetMacAddr etc. declarations placeholder

// HPR_GetAddressByName declaration placeholder
// HPR_DECLARE hostent* CALLBACK COMM_GetAddressByName(const char* pName);

inline uint16 COMM_Htons(uint16 nHostShort)
{
    return htons(nHostShort);
}

inline uint16 COMM_Ntohs(uint16 nNetShort)
{
    return ntohs(nNetShort);
}

inline uint32 COMM_Htonl(uint32 nHostLong)
{
    return htonl(nHostLong);
}

inline uint32 COMM_Ntohl(uint32 nNetLong)
{
    return ntohl(nNetLong);
}

inline uint64 COMM_Htonll(uint64 nHostLongLong)
{
    if (COMM_Htonl(1) == 1)
    {
        return nHostLongLong;
    }
    return (static_cast<uint64>(COMM_Htonl(static_cast<uint32>(nHostLongLong))) << 32) |
           COMM_Htonl(static_cast<uint32>(nHostLongLong >> 32));
}

inline uint64 COMM_Ntohll(uint64 nNetLongLong)
{
    return COMM_Htonll(nNetLongLong);
}

namespace comm
{
struct ResolvedAddress
{
    int32 family;
    int32 sock_type;
    int32 protocol;
    std::string ip;
    uint16 port;
    COMM_ADDR_T raw;
};

struct InterfaceAddress
{
    int32 family;
    std::string ip;
    std::string netmask;
};

struct NetworkInterface
{
    std::string name;
    std::string description;
    std::string mac;
    bool is_up;
    bool is_loopback;
    std::vector<InterfaceAddress> addresses;
};

// Output is replaced on success and left unchanged on error.
bool GetHostName(std::string& out_name, ErrorCode* out_err = nullptr);
bool ResolveHost(const std::string& host, uint16 port, std::vector<ResolvedAddress>& out_addrs,
                 int32 family_hint = 0, ErrorCode* out_err = nullptr);
bool GetNetworkInterfaces(std::vector<NetworkInterface>& out_interfaces, ErrorCode* out_err = nullptr);
}

#endif
