#ifndef COMM_DETAIL_CPUINFO_WIN_H
#define COMM_DETAIL_CPUINFO_WIN_H

#include <windows.h>
#include <memory>
#include <new>

namespace comm
{
namespace detail
{

inline uint64 CpuFileTimeTicks(const FILETIME& time)
{
    return (static_cast<uint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

inline bool ReadCpuTimes(CpuTimes& times)
{
    FILETIME idle = {};
    FILETIME kernel = {};
    FILETIME user = {};
    if (!::GetSystemTimes(&idle, &kernel, &user))
    {
        return false;
    }
    // Kernel time already includes idle. Keep user separate to detect either counter wrapping.
    times = CpuTimes{CpuFileTimeTicks(idle), CpuFileTimeTicks(kernel), CpuFileTimeTicks(user)};
    return true;
}

inline uint32 ReadLogicalCpuCount()
{
    const DWORD count = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (count != 0)
    {
        return static_cast<uint32>(count);
    }
    SYSTEM_INFO info = {};
    ::GetSystemInfo(&info);
    return static_cast<uint32>(info.dwNumberOfProcessors);
}

inline bool ReadMemoryInfo(MemoryInfo& info)
{
    MEMORYSTATUSEX status = {};
    status.dwLength = static_cast<DWORD>(sizeof(status));
    if (!::GlobalMemoryStatusEx(&status) || status.ullTotalPhys == 0)
    {
        return false;
    }
    const uint64 available = status.ullAvailPhys > status.ullTotalPhys ? status.ullTotalPhys : status.ullAvailPhys;
    info = MemoryInfo{status.ullTotalPhys, available};
    return true;
}

inline uint32 ReadCacheLineSize()
{
    using Entry = SYSTEM_LOGICAL_PROCESSOR_INFORMATION;
    DWORD bytes = 0;
    if (::GetLogicalProcessorInformation(nullptr, &bytes) || ::GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        bytes == 0 || bytes % sizeof(Entry) != 0)
    {
        return 0;
    }
    const std::size_t capacity = bytes / sizeof(Entry);
    std::unique_ptr<Entry[]> entries(new (std::nothrow) Entry[capacity]);
    if (!entries || !::GetLogicalProcessorInformation(entries.get(), &bytes) ||
        bytes % sizeof(Entry) != 0 || bytes / sizeof(Entry) > capacity)
    {
        return 0;
    }
    for (std::size_t i = 0; i < bytes / sizeof(Entry); ++i)
    {
        const Entry& entry = entries[i];
        if (entry.Relationship == RelationCache && entry.Cache.Level == 1 &&
            (entry.Cache.Type == CacheData || entry.Cache.Type == CacheUnified) && entry.Cache.LineSize != 0)
        {
            return entry.Cache.LineSize;
        }
    }
    return 0;
}

}
}

#endif
