#include "comm_netdb.h"

#include <net/if_dl.h>

namespace comm
{
namespace netdb_detail
{
bool GetLinkAddress(const sockaddr* addr, const unsigned char*& bytes, size_t& count)
{
    const size_t data_offset = offsetof(sockaddr_dl, sdl_data);
    if (addr->sa_family != AF_LINK || addr->sa_len < data_offset)
    {
        return false;
    }
    const sockaddr_dl* link = reinterpret_cast<const sockaddr_dl*>(addr);
    if (link->sdl_alen == 0 || data_offset + link->sdl_nlen + link->sdl_alen > link->sdl_len)
    {
        return false;
    }
    bytes = reinterpret_cast<const unsigned char*>(LLADDR(link));
    count = link->sdl_alen;
    return true;
}
}
}
