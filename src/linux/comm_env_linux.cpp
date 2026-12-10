#include "comm_env.h"
#include "comm_fs.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>

#include <unistd.h>

namespace comm
{
namespace
{
struct Field
{
    const char* key;
    uint64 bytes;
    bool present;
};

ErrorCode FindField(const std::string& text, Field& field)
{
    const std::string prefix = std::string(field.key) + ':';
    for (size_t start = 0; start < text.size();)
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        if (text.compare(start, prefix.size(), prefix) == 0)
        {
            const size_t first = text.find_first_not_of(" \t", start + prefix.size());
            if (first >= end || text[first] < '0' || text[first] > '9')
            {
                return ErrorCode::kIoError;
            }
            const char* const base = text.c_str();
            char* after = nullptr;
            errno = 0;
            const unsigned long long value = std::strtoull(base + first, &after, 10);
            const uint64 kibibyte = 1024;
            if (errno == ERANGE || value > std::numeric_limits<uint64>::max() / kibibyte)
            {
                return ErrorCode::kOverflow;
            }
            const size_t unit = text.find_first_not_of(" \t", static_cast<size_t>(after - base));
            if (unit >= end || end - unit != 2 || text.compare(unit, 2, "kB") != 0)
            {
                return ErrorCode::kIoError;
            }
            field.bytes = static_cast<uint64>(value) * kibibyte;
            field.present = true;
            return ErrorCode::kOk;
        }
        if (end == text.size())
        {
            break;
        }
        start = end + 1;
    }
    return ErrorCode::kOk;
}

bool MemoryBytes(bool available, uint64& out_bytes, ErrorCode* out_err)
{
    std::string text;
    if (!FileSystem::ReadAllText("/proc/meminfo", text, out_err))
    {
        return false;
    }
    Field field = {available ? "MemAvailable" : "MemTotal", 0, false};
    ErrorCode error = FindField(text, field);
    uint64 bytes = field.bytes;
    if (error == ErrorCode::kOk && !field.present && available)
    {
        Field fallback[] = {{"MemFree", 0, false}, {"Buffers", 0, false}, {"Cached", 0, false}};
        for (Field& part : fallback)
        {
            error = FindField(text, part);
            if (error != ErrorCode::kOk || !part.present)
            {
                error = error == ErrorCode::kOk ? ErrorCode::kNotFound : error;
                break;
            }
            if (part.bytes > std::numeric_limits<uint64>::max() - bytes)
            {
                error = ErrorCode::kOverflow;
                break;
            }
            bytes += part.bytes;
        }
    }
    else if (error == ErrorCode::kOk && !field.present)
    {
        error = ErrorCode::kNotFound;
    }
    if (error == ErrorCode::kOk)
    {
        out_bytes = bytes;
    }
    SetError(out_err, error);
    return error == ErrorCode::kOk;
}
}

uint32 Env::ProcessorCount()
{
    const long count = sysconf(_SC_NPROCESSORS_ONLN);
    if (count < 1)
    {
        return 1;
    }
    const uint64 limit = std::numeric_limits<uint32>::max();
    return static_cast<uint32>(std::min(static_cast<uint64>(count), limit));
}

bool Env::TotalMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    return MemoryBytes(false, out_bytes, out_err);
}

bool Env::AvailableMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    return MemoryBytes(true, out_bytes, out_err);
}
}
