#include "comm_env.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <sys/utsname.h>
#include <unistd.h>

namespace comm
{
namespace
{
bool Result(ErrorCode code, ErrorCode* out_err)
{
    SetError(out_err, code);
    return code == ErrorCode::kOk;
}

bool ValidName(const std::string& name)
{
    return !name.empty() && name.find('=') == std::string::npos &&
           name.find('\0') == std::string::npos;
}
}

bool Env::Get(const std::string& name, std::string& out_value, ErrorCode* out_err)
{
    if (!ValidName(name))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    const char* value = std::getenv(name.c_str());
    if (value == nullptr)
    {
        return Result(ErrorCode::kNotFound, out_err);
    }
    out_value.assign(value);
    return Result(ErrorCode::kOk, out_err);
}

bool Env::Set(const std::string& name, const std::string& value, ErrorCode* out_err)
{
    if (!ValidName(name) || value.find('\0') != std::string::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Result(setenv(name.c_str(), value.c_str(), 1) == 0 ? ErrorCode::kOk : MapErrno(errno),
                  out_err);
}

bool Env::Unset(const std::string& name, ErrorCode* out_err)
{
    if (!ValidName(name))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Result(unsetenv(name.c_str()) == 0 ? ErrorCode::kOk : MapErrno(errno), out_err);
}

std::string Env::OsName()
{
#if defined(COMM_OS_ANDROID)
    return "Android";
#elif defined(COMM_OS_IOS)
    return "iOS";
#elif defined(COMM_OS_MACOS)
    return "macOS";
#else
    return "Linux";
#endif
}

std::string Env::OsVersion()
{
    struct utsname info = {};
    return uname(&info) == 0 ? info.release : "";
}

std::string Env::ArchName()
{
#if defined(COMM_ARCH_X64)
    return "x86_64";
#elif defined(COMM_ARCH_X86)
    return "x86";
#elif defined(COMM_ARCH_ARM64)
    return "arm64";
#else
    return "arm";
#endif
}

bool Env::HostName(std::string& out_name, ErrorCode* out_err)
{
    std::vector<char> buffer(256);
    for (;;)
    {
        // A successful but unterminated result can indicate truncation.
        std::fill(buffer.begin(), buffer.end(), '\1');
        if (gethostname(buffer.data(), buffer.size()) == 0)
        {
            const bool terminated = std::memchr(buffer.data(), '\0', buffer.size()) != nullptr;
            buffer.back() = '\0';
            if (terminated)
            {
                out_name.assign(buffer.data());
                return Result(ErrorCode::kOk, out_err);
            }
        }
        else if (errno != ENAMETOOLONG)
        {
            return Result(MapErrno(errno), out_err);
        }
        if (buffer.size() > buffer.max_size() / 2)
        {
            return Result(ErrorCode::kOverflow, out_err);
        }
        buffer.resize(buffer.size() * 2);
    }
}

uint64 Env::Pid()
{
    return static_cast<uint64>(getpid());
}

uint64 Env::Ppid()
{
    return static_cast<uint64>(getppid());
}
}
