#include "comm_netdb.h"
#include "comm_addr.h"

#include <algorithm>
#include <climits>
#include <memory>

#if defined(COMM_OS_WINDOWS)
#include "comm_socket.h"
#else
#include <unistd.h>
#endif

namespace comm
{
namespace
{
#if defined(COMM_OS_WINDOWS)
class WinsockScope
{
public:
    WinsockScope() : active(Socket::Init() == RET_OK)
    {
    }

    ~WinsockScope()
    {
        if (active)
        {
            Socket::Cleanup();
        }
    }

    WinsockScope(const WinsockScope&) = delete;
    WinsockScope& operator=(const WinsockScope&) = delete;
    const bool active;
};
#endif

ErrorCode ResolverError(int code)
{
#if defined(EAI_SYSTEM)
    if (code == EAI_SYSTEM)
    {
        return LastSystemError();
    }
#endif
    if (code == EAI_AGAIN)
    {
        return ErrorCode::kWouldBlock;
    }
    if (code == EAI_NONAME
#if defined(EAI_NODATA)
        || code == EAI_NODATA
#endif
    )
    {
        return ErrorCode::kNotFound;
    }
    if (code == EAI_FAMILY)
    {
        return ErrorCode::kNotSupported;
    }
    if (code == EAI_MEMORY)
    {
        return ErrorCode::kOutOfMemory;
    }
#if defined(COMM_OS_WINDOWS)
    return MapSocketError(code);
#else
    return ErrorCode::kError;
#endif
}
}

bool GetHostName(std::string& out_name, ErrorCode* out_err)
{
#if defined(COMM_OS_WINDOWS)
    const WinsockScope network;
    if (!network.active)
    {
        SetError(out_err, LastSocketError());
        return false;
    }
#endif
    const size_t max_capacity = 65536;
    for (size_t capacity = 256; capacity <= max_capacity; capacity *= 2)
    {
        std::vector<char> name(capacity);
        if (::gethostname(name.data(), static_cast<int>(name.size())) != 0)
        {
            const int32 raw_error = RawSocketError();
            const ErrorCode error = MapSocketError(raw_error);
            if (error == ErrorCode::kNameTooLong
#if defined(COMM_OS_WINDOWS)
                || raw_error == WSAEFAULT
#endif
            )
            {
                continue;
            }
            SetError(out_err, error);
            return false;
        }
        const auto end = std::find(name.begin(), name.end(), '\0');
        if (end != name.end())
        {
            out_name.assign(name.begin(), end);
            SetError(out_err, ErrorCode::kOk);
            return true;
        }
    }
    SetError(out_err, ErrorCode::kNameTooLong);
    return false;
}

bool ResolveHost(const std::string& host, uint16 port, std::vector<ResolvedAddress>& out_addrs,
                 int32 family_hint, ErrorCode* out_err)
{
    if (host.empty() || host.find('\0') != std::string::npos ||
        (family_hint != 0 && family_hint != AF_UNSPEC && family_hint != AF_INET && family_hint != AF_INET6))
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return false;
    }
#if !defined(OS_SUPPORT_IPV6)
    if (family_hint == AF_INET6)
    {
        SetError(out_err, ErrorCode::kNotSupported);
        return false;
    }
#endif
#if defined(COMM_OS_WINDOWS)
    const WinsockScope network;
    if (!network.active)
    {
        SetError(out_err, LastSocketError());
        return false;
    }
#endif
    addrinfo hints = {};
    hints.ai_family = family_hint == 0 ? AF_UNSPEC : family_hint;
    hints.ai_flags = AI_NUMERICSERV;
    const std::string service = std::to_string(port);
    addrinfo* first = nullptr;
    const int result = ::getaddrinfo(host.c_str(), service.c_str(), &hints, &first);
    if (result != 0)
    {
        SetError(out_err, ResolverError(result));
        return false;
    }
    const std::unique_ptr<addrinfo, decltype(&::freeaddrinfo)> addresses(first, ::freeaddrinfo);
    std::vector<ResolvedAddress> resolved;
    for (const addrinfo* entry = addresses.get(); entry; entry = entry->ai_next)
    {
        ResolvedAddress address = {};
        if (static_cast<size_t>(entry->ai_addrlen) > static_cast<size_t>(INT_MAX) ||
            CommAddr::MakeAddr(entry->ai_addr, static_cast<int32>(entry->ai_addrlen), &address.raw) != RET_OK)
        {
            continue;
        }
        address.family = entry->ai_family;
        address.sock_type = entry->ai_socktype;
        address.protocol = entry->ai_protocol;
        address.ip = CommAddr::ToString(&address.raw);
        address.port = CommAddr::GetAddrPort(&address.raw);
        if (!address.ip.empty())
        {
            resolved.push_back(std::move(address));
        }
    }
    if (resolved.empty())
    {
        SetError(out_err, ErrorCode::kNotFound);
        return false;
    }
    out_addrs.swap(resolved);
    SetError(out_err, ErrorCode::kOk);
    return true;
}

namespace netdb_detail
{
std::string FormatMac(const unsigned char* bytes, size_t count)
{
    if (count == 0)
    {
        return std::string();
    }
    static const char digits[] = "0123456789abcdef";
    std::string mac(count * 3 - 1, ':');
    for (size_t i = 0; i < count; ++i)
    {
        mac[i * 3] = digits[bytes[i] >> 4];
        mac[i * 3 + 1] = digits[bytes[i] & 15];
    }
    return mac;
}
}
}
