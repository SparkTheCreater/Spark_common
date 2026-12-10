/**
 * @file    comm_cpuInfo.h
 * @brief   Cross-platform CPU info (usage/temp) helpers
 *
 * - Linux: read /proc/stat for usage, thermal_zone0 for temp (best-effort)
 * - Windows: GetSystemTimes for usage
 * - iOS: host_statistics64 for usage
 *
 * Header-only implementation.
 */
#ifndef __COMM_CPUINFO_H__
#define __COMM_CPUINFO_H__

#include "comm_types.h"

#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <chrono>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#elif defined(__APPLE__)
    #include <TargetConditionals.h>
    #if defined(TARGET_OS_IPHONE) && (TARGET_OS_IPHONE == 1)
        #include <mach/mach.h>
        #include <mach/host_info.h>
        #include <mach/mach_host.h>
    #endif
#endif

namespace comm
{

struct CpuInfoSnapshot
{
    double usage_percent;   // 0.0 ~ 100.0
    bool has_usage;

    double temp_celsius;    // if available
    bool has_temp;
};

namespace detail
{
inline double clamp01_100(double v)
{
    if (v < 0.0) return 0.0;
    if (v > 100.0) return 100.0;
    return v;
}

inline void SleepMs(uint32 ms)
{
#if defined(_WIN32)
    ::Sleep(ms);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
}
}

/**
 * @brief Get averaged CPU usage percent since last call.
 * @details First call returns 0 and initializes baseline.
 */
inline bool GetCpuUsagePercent(double& out_percent)
{
#if defined(__linux__)
    // Linux: /proc/stat "cpu" line (user nice system idle iowait irq softirq steal ...)
    static std::mutex mtx;
    static uint64 prev_total = 0;
    static uint64 prev_idle = 0; // idleAll = idle + iowait

    std::lock_guard<std::mutex> lock(mtx);

    // Use stdio to keep dependencies minimal and fast.
    FILE* fp = fopen("/proc/stat", "r");
    if (!fp)
    {
        out_percent = 0.0;
        return false;
    }

    char tag[8] = {0};
    unsigned long long user=0, nice=0, system=0, idle=0, iowait=0, irq=0, softirq=0, steal=0;
    // Read first line; must be "cpu"
    int n = fscanf(fp, "%7s %llu %llu %llu %llu %llu %llu %llu %llu",
                   tag, &user, &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
    fclose(fp);
    if (n < 5 || tag[0] != 'c' || tag[1] != 'p' || tag[2] != 'u')
    {
        out_percent = 0.0;
        return false;
    }

    const uint64 idleAll = static_cast<uint64>(idle + iowait);
    const uint64 total = idleAll
        + static_cast<uint64>(user)
        + static_cast<uint64>(nice)
        + static_cast<uint64>(system)
        + static_cast<uint64>(irq)
        + static_cast<uint64>(softirq)
        + static_cast<uint64>(steal);

    double usage = 0.0;
    if (prev_total != 0)
    {
        const uint64 dt = total - prev_total;
        const uint64 di = idleAll - prev_idle;
        if (dt > 0)
        {
            usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
        }
    }
    prev_total = total;
    prev_idle = idleAll;

    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(_WIN32)
    // Windows: GetSystemTimes
    static std::mutex mtx;
    static bool has_prev = false;
    static ULARGE_INTEGER prev_idle = {}, prev_kernel = {}, prev_user = {};

    std::lock_guard<std::mutex> lock(mtx);

    FILETIME idleTime, kernelTime, userTime;
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime))
    {
        out_percent = 0.0;
        return false;
    }

    ULARGE_INTEGER idle = {}, kernel = {}, user = {};
    idle.LowPart = idleTime.dwLowDateTime; idle.HighPart = idleTime.dwHighDateTime;
    kernel.LowPart = kernelTime.dwLowDateTime; kernel.HighPart = kernelTime.dwHighDateTime;
    user.LowPart = userTime.dwLowDateTime; user.HighPart = userTime.dwHighDateTime;

    double usage = 0.0;
    if (has_prev)
    {
        const unsigned long long di = idle.QuadPart - prev_idle.QuadPart;
        const unsigned long long dk = kernel.QuadPart - prev_kernel.QuadPart;
        const unsigned long long du = user.QuadPart - prev_user.QuadPart;
        const unsigned long long dt = dk + du;
        if (dt > 0)
        {
            usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
        }
    }

    prev_idle = idle; prev_kernel = kernel; prev_user = user;
    has_prev = true;

    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(__APPLE__)
    // iOS: mach host_statistics
    #if defined(TARGET_OS_IPHONE) && (TARGET_OS_IPHONE == 1)
        static std::mutex mtx;
        static bool has_prev = false;
        static uint64 prev_total = 0;
        static uint64 prev_idle = 0;

        std::lock_guard<std::mutex> lock(mtx);

        host_cpu_load_info_data_t cpuinfo;
        mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
        kern_return_t kr = host_statistics(mach_host_self(),
                                           HOST_CPU_LOAD_INFO,
                                           reinterpret_cast<host_info_t>(&cpuinfo),
                                           &count);
        if (kr != KERN_SUCCESS)
        {
            out_percent = 0.0;
            return false;
        }

        const uint64 user = cpuinfo.cpu_ticks[CPU_STATE_USER];
        const uint64 sys  = cpuinfo.cpu_ticks[CPU_STATE_SYSTEM];
        const uint64 idle = cpuinfo.cpu_ticks[CPU_STATE_IDLE];
        const uint64 nice = cpuinfo.cpu_ticks[CPU_STATE_NICE];

        const uint64 total = user + sys + idle + nice;
        const uint64 idleAll = idle;

        double usage = 0.0;
        if (has_prev)
        {
            const uint64 dt = total - prev_total;
            const uint64 di = idleAll - prev_idle;
            if (dt > 0)
            {
                usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
            }
        }
        prev_total = total;
        prev_idle = idleAll;
        has_prev = true;

        out_percent = detail::clamp01_100(usage);
        return true;
    #else
        out_percent = 0.0;
        return false;
    #endif

#else
    out_percent = 0.0;
    return false;
#endif
}

/**
 * @brief Get "instant" CPU usage percent using a short sampling window.
 * @details This function does NOT depend on previous calls; it samples twice with a delay.
 *          sample_ms recommended: 100~1000.
 */
inline bool GetCpuUsagePercentInstant(double& out_percent, uint32 sample_ms = 200)
{
    if (sample_ms == 0) sample_ms = 1;

#if defined(__linux__)
    auto read_times = [](uint64& total, uint64& idleAll) -> bool {
        FILE* fp = fopen("/proc/stat", "r");
        if (!fp) return false;
        char tag[8] = {0};
        unsigned long long user=0, nice=0, system=0, idle=0, iowait=0, irq=0, softirq=0, steal=0;
        int n = fscanf(fp, "%7s %llu %llu %llu %llu %llu %llu %llu %llu",
                       tag, &user, &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
        fclose(fp);
        if (n < 5 || tag[0] != 'c' || tag[1] != 'p' || tag[2] != 'u') return false;
        idleAll = static_cast<uint64>(idle + iowait);
        total = idleAll
            + static_cast<uint64>(user)
            + static_cast<uint64>(nice)
            + static_cast<uint64>(system)
            + static_cast<uint64>(irq)
            + static_cast<uint64>(softirq)
            + static_cast<uint64>(steal);
        return true;
    };

    uint64 t1=0, i1=0, t2=0, i2=0;
    if (!read_times(t1, i1)) { out_percent = 0.0; return false; }
    detail::SleepMs(sample_ms);
    if (!read_times(t2, i2)) { out_percent = 0.0; return false; }
    const uint64 dt = t2 - t1;
    const uint64 di = i2 - i1;
    double usage = 0.0;
    if (dt > 0)
    {
        usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
    }
    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(_WIN32)
    auto read_times = [](ULARGE_INTEGER& idle, ULARGE_INTEGER& kernel, ULARGE_INTEGER& user) -> bool {
        FILETIME idleTime, kernelTime, userTime;
        if (!GetSystemTimes(&idleTime, &kernelTime, &userTime)) return false;
        idle.LowPart = idleTime.dwLowDateTime; idle.HighPart = idleTime.dwHighDateTime;
        kernel.LowPart = kernelTime.dwLowDateTime; kernel.HighPart = kernelTime.dwHighDateTime;
        user.LowPart = userTime.dwLowDateTime; user.HighPart = userTime.dwHighDateTime;
        return true;
    };

    ULARGE_INTEGER i1={}, k1={}, u1={}, i2={}, k2={}, u2={};
    if (!read_times(i1, k1, u1)) { out_percent = 0.0; return false; }
    detail::SleepMs(sample_ms);
    if (!read_times(i2, k2, u2)) { out_percent = 0.0; return false; }
    const unsigned long long di = i2.QuadPart - i1.QuadPart;
    const unsigned long long dt = (k2.QuadPart - k1.QuadPart) + (u2.QuadPart - u1.QuadPart);
    double usage = 0.0;
    if (dt > 0)
    {
        usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
    }
    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(__APPLE__)
    #if defined(TARGET_OS_IPHONE) && (TARGET_OS_IPHONE == 1)
        auto read_times = [](uint64& total, uint64& idleAll) -> bool {
            host_cpu_load_info_data_t cpuinfo;
            mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
            kern_return_t kr = host_statistics(mach_host_self(),
                                               HOST_CPU_LOAD_INFO,
                                               reinterpret_cast<host_info_t>(&cpuinfo),
                                               &count);
            if (kr != KERN_SUCCESS) return false;
            const uint64 user = cpuinfo.cpu_ticks[CPU_STATE_USER];
            const uint64 sys  = cpuinfo.cpu_ticks[CPU_STATE_SYSTEM];
            const uint64 idle = cpuinfo.cpu_ticks[CPU_STATE_IDLE];
            const uint64 nice = cpuinfo.cpu_ticks[CPU_STATE_NICE];
            idleAll = idle;
            total = user + sys + idle + nice;
            return true;
        };

        uint64 t1=0, i1=0, t2=0, i2=0;
        if (!read_times(t1, i1)) { out_percent = 0.0; return false; }
        detail::SleepMs(sample_ms);
        if (!read_times(t2, i2)) { out_percent = 0.0; return false; }
        const uint64 dt = t2 - t1;
        const uint64 di = i2 - i1;
        double usage = 0.0;
        if (dt > 0)
        {
            usage = 100.0 * (1.0 - static_cast<double>(di) / static_cast<double>(dt));
        }
        out_percent = detail::clamp01_100(usage);
        return true;
    #else
        out_percent = 0.0;
        return false;
    #endif

#else
    (void)sample_ms;
    out_percent = 0.0;
    return false;
#endif
}

/**
 * @brief Get CPU usage percent absolute value (since boot average).
 * @details Uses ONE snapshot of cumulative counters:
 *          usage = 100 * (1 - idleAll / total).
 *          This is stateless and does not require delta.
 */
inline bool GetCpuUsagePercentAbsolute(double& out_percent)
{
#if defined(__linux__)
    FILE* fp = fopen("/proc/stat", "r");
    if (!fp)
    {
        out_percent = 0.0;
        return false;
    }

    char tag[8] = {0};
    unsigned long long user=0, nice=0, system=0, idle=0, iowait=0, irq=0, softirq=0, steal=0;
    int n = fscanf(fp, "%7s %llu %llu %llu %llu %llu %llu %llu %llu",
                   tag, &user, &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
    fclose(fp);
    if (n < 5 || tag[0] != 'c' || tag[1] != 'p' || tag[2] != 'u')
    {
        out_percent = 0.0;
        return false;
    }

    const uint64 idleAll = static_cast<uint64>(idle + iowait);
    const uint64 total = idleAll
        + static_cast<uint64>(user)
        + static_cast<uint64>(nice)
        + static_cast<uint64>(system)
        + static_cast<uint64>(irq)
        + static_cast<uint64>(softirq)
        + static_cast<uint64>(steal);

    double usage = 0.0;
    if (total > 0)
    {
        usage = 100.0 * (1.0 - static_cast<double>(idleAll) / static_cast<double>(total));
    }
    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(_WIN32)
    FILETIME idleTime, kernelTime, userTime;
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime))
    {
        out_percent = 0.0;
        return false;
    }
    ULARGE_INTEGER idle = {}, kernel = {}, user = {};
    idle.LowPart = idleTime.dwLowDateTime; idle.HighPart = idleTime.dwHighDateTime;
    kernel.LowPart = kernelTime.dwLowDateTime; kernel.HighPart = kernelTime.dwHighDateTime;
    user.LowPart = userTime.dwLowDateTime; user.HighPart = userTime.dwHighDateTime;

    const unsigned long long total = kernel.QuadPart + user.QuadPart;
    double usage = 0.0;
    if (total > 0)
    {
        usage = 100.0 * (1.0 - static_cast<double>(idle.QuadPart) / static_cast<double>(total));
    }
    out_percent = detail::clamp01_100(usage);
    return true;

#elif defined(__APPLE__)
    #if defined(TARGET_OS_IPHONE) && (TARGET_OS_IPHONE == 1)
        host_cpu_load_info_data_t cpuinfo;
        mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
        kern_return_t kr = host_statistics(mach_host_self(),
                                           HOST_CPU_LOAD_INFO,
                                           reinterpret_cast<host_info_t>(&cpuinfo),
                                           &count);
        if (kr != KERN_SUCCESS)
        {
            out_percent = 0.0;
            return false;
        }
        const uint64 user = cpuinfo.cpu_ticks[CPU_STATE_USER];
        const uint64 sys  = cpuinfo.cpu_ticks[CPU_STATE_SYSTEM];
        const uint64 idle = cpuinfo.cpu_ticks[CPU_STATE_IDLE];
        const uint64 nice = cpuinfo.cpu_ticks[CPU_STATE_NICE];
        const uint64 total = user + sys + idle + nice;

        double usage = 0.0;
        if (total > 0)
        {
            usage = 100.0 * (1.0 - static_cast<double>(idle) / static_cast<double>(total));
        }
        out_percent = detail::clamp01_100(usage);
        return true;
    #else
        out_percent = 0.0;
        return false;
    #endif

#else
    out_percent = 0.0;
    return false;
#endif
}

/**
 * @brief Get CPU usage percent using a fixed 1-second delta window.
 * @details Stateless: internally samples twice with a 1000ms sleep.
 */
inline bool GetCpuUsagePercentDelta1s(double& out_percent)
{
    return GetCpuUsagePercentInstant(out_percent, 1000);
}

/**
 * @brief Get CPU temperature in Celsius if available.
 */
inline bool GetCpuTemperatureC(double& out_celsius)
{
#if defined(__linux__)
    FILE* fp = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!fp)
    {
        out_celsius = 0.0;
        return false;
    }
    long v = 0;
    int n = fscanf(fp, "%ld", &v);
    fclose(fp);
    if (n != 1)
    {
        out_celsius = 0.0;
        return false;
    }
    out_celsius = static_cast<double>(v) / 1000.0;
    return true;
#else
    out_celsius = 0.0;
    return false;
#endif
}

inline CpuInfoSnapshot GetCpuInfo()
{
    CpuInfoSnapshot s{};
    s.usage_percent = 0.0;
    s.temp_celsius = 0.0;
    s.has_usage = GetCpuUsagePercent(s.usage_percent);
    s.has_temp = GetCpuTemperatureC(s.temp_celsius);
    return s;
}

} // namespace comm

#endif // __COMM_CPUINFO_H__

