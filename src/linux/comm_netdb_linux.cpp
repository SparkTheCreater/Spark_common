#include "comm_netdb.h"

#include <netpacket/packet.h>

namespace comm
{
namespace netdb_detail
{
bool GetLinkAddress(const sockaddr* addr, const unsigned char*& bytes, size_t& count)
{
    if (addr->sa_family != AF_PACKET)
    {
        return false;
    }
    const sockaddr_ll* link = reinterpret_cast<const sockaddr_ll*>(addr);
    if (link->sll_halen == 0 || link->sll_halen > sizeof(link->sll_addr))
    {
        return false;
    }
    bytes = link->sll_addr;
    count = link->sll_halen;
    return true;
}
}
}
