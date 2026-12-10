#ifndef __COMM_CPUINFO_H__
#define __COMM_CPUINFO_H__

#include "comm_types.h"

#include <chrono>
#include <mutex>
#include <thread>

namespace comm
{

struct CpuInfoSnapshot
{
    double usage_percent;
    bool has_usage;
    double temp_celsius;
    bool has_temp;
};

struct MemoryInfo
{
    uint64 total_bytes;
    uint64 available_bytes;
};

namespace detail
{

struct CpuTimes
{
    uint64 idle;
    uint64 total;
    uint64 extra_total; // GetSystemTimes supplies kernel and user as separate counters.
};

inline double CpuUsageDelta(const CpuTimes& before, const CpuTimes& after)
{
    if (after.idle < before.idle || after.total < before.total || after.extra_total < before.extra_total)
    {
        return 0.0;
    }
    const uint64 total = after.total - before.total;
    const uint64 extra = after.extra_total - before.extra_total;
    if (extra > UINT64_MAX - total)
    {
        return 0.0;
    }
    const uint64 elapsed = total + extra;
    const uint64 idle = after.idle - before.idle;
    if (elapsed == 0 || idle > elapsed)
    {
        return 0.0;
    }
    return 100.0 * (static_cast<double>(elapsed - idle) / static_cast<double>(elapsed));
}

}
}

#if defined(COMM_OS_WINDOWS)
#include "detail/comm_cpuInfo_win.h"
#elif defined(COMM_OS_APPLE)
#include "detail/comm_cpuInfo_macos.h"
#else
#include "detail/comm_cpuInfo_linux.h"
#endif

namespace comm
{

// Average since the previous successful call. The first call initializes the baseline.
inline bool GetCpuUsagePercent(double& out_percent)
{
    static std::mutex mutex;
    static detail::CpuTimes previous = {};
    static bool has_previous = false;
    std::lock_guard<std::mutex> lock(mutex);
    detail::CpuTimes current = {};
    out_percent = 0.0;
    if (!detail::ReadCpuTimes(current))
    {
        return false;
    }
    if (has_previous)
    {
        out_percent = detail::CpuUsageDelta(previous, current);
    }
    previous = current;
    has_previous = true;
    return true;
}

// Sample twice without changing the baseline used by GetCpuUsagePercent.
inline bool GetCpuUsagePercentInstant(double& out_percent, uint32 sample_ms = 200)
{
    detail::CpuTimes before = {};
    detail::CpuTimes after = {};
    out_percent = 0.0;
    if (!detail::ReadCpuTimes(before))
    {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(sample_ms == 0 ? 1U : sample_ms));
    if (!detail::ReadCpuTimes(after))
    {
        return false;
    }
    out_percent = detail::CpuUsageDelta(before, after);
    return true;
}

// Average since boot, from one cumulative snapshot.
inline bool GetCpuUsagePercentAbsolute(double& out_percent)
{
    detail::CpuTimes times = {};
    out_percent = 0.0;
    if (!detail::ReadCpuTimes(times))
    {
        return false;
    }
    out_percent = detail::CpuUsageDelta(detail::CpuTimes{}, times);
    return true;
}

inline bool GetCpuUsagePercentDelta1s(double& out_percent)
{
    return GetCpuUsagePercentInstant(out_percent, 1000);
}

inline bool GetCpuTemperatureC(double& out_celsius)
{
    out_celsius = 0.0;
#if defined(COMM_OS_LINUX) || defined(COMM_OS_ANDROID)
    return detail::ReadCpuTemperature(out_celsius);
#else
    return false;
#endif
}

inline CpuInfoSnapshot GetCpuInfo()
{
    CpuInfoSnapshot snapshot = {};
    snapshot.has_usage = GetCpuUsagePercent(snapshot.usage_percent);
    snapshot.has_temp = GetCpuTemperatureC(snapshot.temp_celsius);
    return snapshot;
}

inline uint32 GetLogicalCpuCount()
{
    const uint32 count = detail::ReadLogicalCpuCount();
    return count == 0 ? static_cast<uint32>(std::thread::hardware_concurrency()) : count;
}

inline bool GetMemoryInfo(MemoryInfo& out_info)
{
    out_info = MemoryInfo{};
    return detail::ReadMemoryInfo(out_info);
}

inline uint32 GetCacheLineSize()
{
    const uint32 size = detail::ReadCacheLineSize();
    return size == 0 ? 64U : size;
}

}

#endif
