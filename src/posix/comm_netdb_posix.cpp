#include "comm_netdb.h"

#include <algorithm>
#include <cstring>
#include <ifaddrs.h>
#include <map>
#include <memory>
#include <net/if.h>
#include <utility>

namespace comm
{
namespace netdb_detail
{
std::string FormatMac(const unsigned char* bytes, size_t count);
bool GetLinkAddress(const sockaddr* addr, const unsigned char*& bytes, size_t& count);
}

namespace
{
template <typename Address>
Address CopyAddress(const sockaddr* native)
{
    Address value = {};
#if defined(COMM_OS_APPLE)
    // Darwin can return a compact sockaddr for a netmask with trailing zeros.
    const size_t size = std::min(sizeof(value), static_cast<size_t>(native->sa_len));
#else
    const size_t size = sizeof(value);
#endif
    std::memcpy(&value, native, size);
    return value;
}

std::string AddressText(const sockaddr* native, int32 family)
{
    if (!native)
    {
        return std::string();
    }
    char text[INET6_ADDRSTRLEN];
    const char* result = nullptr;
    if (family == AF_INET)
    {
        const auto address = CopyAddress<sockaddr_in>(native);
        result = ::inet_ntop(family, &address.sin_addr, text, sizeof(text));
    }
    else if (family == AF_INET6)
    {
        const auto address = CopyAddress<sockaddr_in6>(native);
        result = ::inet_ntop(family, &address.sin6_addr, text, sizeof(text));
    }
    return result ? result : "";
}
}

bool GetNetworkInterfaces(std::vector<NetworkInterface>& out_interfaces, ErrorCode* out_err)
{
    ifaddrs* first = nullptr;
    if (::getifaddrs(&first) != 0)
    {
        SetError(out_err, LastSystemError());
        return false;
    }
    const std::unique_ptr<ifaddrs, decltype(&::freeifaddrs)> addresses(first, ::freeifaddrs);
    std::vector<NetworkInterface> interfaces;
    std::map<std::string, size_t> by_name;
    for (const ifaddrs* entry = addresses.get(); entry; entry = entry->ifa_next)
    {
        if (!entry->ifa_name)
        {
            continue;
        }
        const auto found = by_name.emplace(entry->ifa_name, interfaces.size());
        if (found.second)
        {
            NetworkInterface interface = {};
            interface.name = found.first->first;
            interface.is_up = (entry->ifa_flags & IFF_UP) != 0;
            interface.is_loopback = (entry->ifa_flags & IFF_LOOPBACK) != 0;
            interfaces.push_back(std::move(interface));
        }
        NetworkInterface& interface = interfaces[found.first->second];
        if (!entry->ifa_addr)
        {
            continue;
        }
        const int32 family = entry->ifa_addr->sa_family;
        if (family == AF_INET || family == AF_INET6)
        {
            InterfaceAddress address = {family, AddressText(entry->ifa_addr, family), std::string()};
            if (!address.ip.empty())
            {
                address.netmask = AddressText(entry->ifa_netmask, family);
                interface.addresses.push_back(std::move(address));
            }
        }
        else
        {
            const unsigned char* bytes = nullptr;
            size_t count = 0;
            if (netdb_detail::GetLinkAddress(entry->ifa_addr, bytes, count))
            {
                interface.mac = netdb_detail::FormatMac(bytes, count);
            }
        }
    }
    out_interfaces.swap(interfaces);
    SetError(out_err, ErrorCode::kOk);
    return true;
}
}
