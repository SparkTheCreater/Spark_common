#ifndef COMM_ENV_H
#define COMM_ENV_H

#include "comm_error.h"
#include "comm_platform.h"

#include <string>

namespace comm
{
class Env
{
public:
    // UTF-8 names and values. Empty values are distinct from missing names.
    // Environment changes are process-wide; synchronize access with mutations
    // when other threads can read or write the environment through any API.
    static bool Get(const std::string& name, std::string& out_value, ErrorCode* out_err = nullptr);
    static bool Set(const std::string& name, const std::string& value, ErrorCode* out_err = nullptr);
    // Removing a missing name succeeds.
    static bool Unset(const std::string& name, ErrorCode* out_err = nullptr);
    static std::string OsName();
    static std::string OsVersion();
    static std::string ArchName();
    static bool HostName(std::string& out_name, ErrorCode* out_err = nullptr);
    static uint64 Pid();
    static uint64 Ppid();
    static uint32 ProcessorCount();
    static bool TotalMemoryBytes(uint64& out_bytes, ErrorCode* out_err = nullptr);
    static bool AvailableMemoryBytes(uint64& out_bytes, ErrorCode* out_err = nullptr);
};
}

#endif
