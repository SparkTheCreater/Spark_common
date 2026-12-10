#include "comm_netdb.h"
#include "win/win_utf8.h"

#include <iphlpapi.h>
#include <ipifcons.h>

#include <cstdlib>
#include <memory>
#include <utility>

namespace comm
{
namespace netdb_detail
{
std::string FormatMac(const unsigned char* bytes, size_t count);
}

namespace
{
std::string NumericAddress(int32 family, const void* bytes)
{
    char text[INET6_ADDRSTRLEN];
    const char* result = ::inet_ntop(family, bytes, text, sizeof(text));
    return result ? result : "";
}

std::string Netmask(int32 family, uint32 prefix)
{
    const uint32 bits = family == AF_INET ? 32u : 128u;
    if (prefix > bits)
    {
        return std::string();
    }
    unsigned char bytes[16] = {};
    for (uint32 i = 0; i < prefix; ++i)
    {
        bytes[i / 8] |= static_cast<unsigned char>(0x80u >> (i % 8));
    }
    return NumericAddress(family, bytes);
}

void AddAddresses(const IP_ADAPTER_ADDRESSES& adapter, NetworkInterface& nic)
{
    for (const auto* item = adapter.FirstUnicastAddress; item; item = item->Next)
    {
        const sockaddr* address = item->Address.lpSockaddr;
        const int length = item->Address.iSockaddrLength;
        if (!address || length < static_cast<int>(offsetof(sockaddr, sa_family) + sizeof(address->sa_family)))
        {
            continue;
        }
        const int32 family = address->sa_family;
        const void* bytes = nullptr;
        if (family == AF_INET && length >= static_cast<int>(sizeof(sockaddr_in)))
        {
            bytes = &reinterpret_cast<const sockaddr_in*>(address)->sin_addr;
        }
        else if (family == AF_INET6 && length >= static_cast<int>(sizeof(sockaddr_in6)))
        {
            bytes = &reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
        }
        if (bytes)
        {
            InterfaceAddress entry = {family, NumericAddress(family, bytes),
                                      Netmask(family, item->OnLinkPrefixLength)};
            if (!entry.ip.empty())
            {
                nic.addresses.push_back(std::move(entry));
            }
        }
    }
}
}

bool GetNetworkInterfaces(std::vector<NetworkInterface>& out_interfaces, ErrorCode* out_err)
{
    const int max_attempts = 4;
    ULONG size = 15 * 1024;
    ULONG status = ERROR_BUFFER_OVERFLOW;
    std::unique_ptr<void, decltype(&std::free)> buffer(nullptr, std::free);
    for (int attempt = 0; attempt < max_attempts && status == ERROR_BUFFER_OVERFLOW; ++attempt)
    {
        buffer.reset(std::malloc(size));
        if (!buffer)
        {
            SetError(out_err, ErrorCode::kOutOfMemory);
            return false;
        }
        status = ::GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr,
                                         static_cast<IP_ADAPTER_ADDRESSES*>(buffer.get()), &size);
    }
    if (status == ERROR_NO_DATA)
    {
        out_interfaces.clear();
        SetError(out_err, ErrorCode::kOk);
        return true;
    }
    if (status != ERROR_SUCCESS)
    {
        SetError(out_err, status == ERROR_BUFFER_OVERFLOW ? ErrorCode::kOverflow :
                     MapSystemError(static_cast<int32>(status)));
        return false;
    }

    std::vector<NetworkInterface> interfaces;
    const auto* first = static_cast<const IP_ADAPTER_ADDRESSES*>(buffer.get());
    for (const auto* adapter = first; adapter; adapter = adapter->Next)
    {
        NetworkInterface nic = {};
        if ((adapter->FriendlyName && !win_detail::WideToUtf8(adapter->FriendlyName, nic.name, out_err)) ||
            (adapter->Description && !win_detail::WideToUtf8(adapter->Description, nic.description, out_err)))
        {
            return false;
        }
        if (nic.name.empty() && adapter->AdapterName)
        {
            nic.name = adapter->AdapterName;
        }
        if (adapter->PhysicalAddressLength <= sizeof(adapter->PhysicalAddress))
        {
            nic.mac = netdb_detail::FormatMac(adapter->PhysicalAddress, adapter->PhysicalAddressLength);
        }
        nic.is_up = adapter->OperStatus == IfOperStatusUp;
        nic.is_loopback = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
        AddAddresses(*adapter, nic);
        interfaces.push_back(std::move(nic));
    }
    out_interfaces.swap(interfaces);
    SetError(out_err, ErrorCode::kOk);
    return true;
}
}
