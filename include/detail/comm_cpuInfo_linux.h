#ifndef COMM_DETAIL_CPUINFO_LINUX_H
#define COMM_DETAIL_CPUINFO_LINUX_H

#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <unistd.h>

namespace comm
{
namespace detail
{

inline bool ReadCpuTimes(CpuTimes& times)
{
    FILE* file = std::fopen("/proc/stat", "r");
    if (file == nullptr)
    {
        return false;
    }
    char line[512];
    const bool read = std::fgets(line, sizeof(line), file) != nullptr;
    std::fclose(file);
    if (!read)
    {
        return false;
    }
    char tag[8] = {};
    unsigned long long ticks[8] = {};
    const int fields = std::sscanf(line, "%7s %llu %llu %llu %llu %llu %llu %llu %llu",
                                   tag, &ticks[0], &ticks[1], &ticks[2], &ticks[3],
                                   &ticks[4], &ticks[5], &ticks[6], &ticks[7]);
    if (fields < 5 || std::strcmp(tag, "cpu") != 0)
    {
        return false;
    }
    uint64 total = 0;
    for (const uint64 tick : ticks)
    {
        if (tick > UINT64_MAX - total)
        {
            return false;
        }
        total += tick;
    }
    // Linux accounts idle and iowait separately; guest ticks are already included in user/nice.
    times = CpuTimes{ticks[3] + ticks[4], total, 0};
    return true;
}

inline bool ReadThermalValue(const char* path, double& out_celsius)
{
    FILE* file = std::fopen(path, "r");
    if (file == nullptr)
    {
        return false;
    }
    long millidegrees = 0;
    const int read = std::fscanf(file, "%ld", &millidegrees);
    std::fclose(file);
    if (read != 1)
    {
        return false;
    }
    out_celsius = static_cast<double>(millidegrees) / 1000.0;
    return true;
}

inline bool IsThermalZone(const char* name)
{
    const char prefix[] = "thermal_zone";
    if (std::strncmp(name, prefix, sizeof(prefix) - 1) != 0)
    {
        return false;
    }
    const char* number = name + sizeof(prefix) - 1;
    const std::size_t digits = std::strspn(number, "0123456789");
    return digits != 0 && number[digits] == '\0';
}

inline bool ThermalZonePath(char (&path)[128], const char* name, const char* entry)
{
    const int size = std::snprintf(path, sizeof(path), "/sys/class/thermal/%s/%s", name, entry);
    return size >= 0 && static_cast<std::size_t>(size) < sizeof(path);
}

inline bool ReadCpuTemperature(double& out_celsius)
{
    DIR* zones = opendir("/sys/class/thermal");
    if (zones != nullptr)
    {
        const char* const types[] = {"x86_pkg_temp", "cpu", "soc", "coretemp", "k10temp", "acpitz"};
        const std::size_t type_count = sizeof(types) / sizeof(types[0]);
        std::size_t best = type_count;
        while (const dirent* zone = readdir(zones))
        {
            char path[128];
            if (!IsThermalZone(zone->d_name) || !ThermalZonePath(path, zone->d_name, "type"))
            {
                continue;
            }
            FILE* file = std::fopen(path, "r");
            if (file == nullptr)
            {
                continue;
            }
            char type[128];
            const bool read = std::fgets(type, sizeof(type), file) != nullptr;
            std::fclose(file);
            if (!read)
            {
                continue;
            }
            for (char* ch = type; *ch != '\0'; ++ch)
            {
                *ch = static_cast<char>(std::tolower(static_cast<unsigned char>(*ch)));
            }
            for (std::size_t rank = 0; rank < best; ++rank)
            {
                if (std::strstr(type, types[rank]) != nullptr && ThermalZonePath(path, zone->d_name, "temp") &&
                    ReadThermalValue(path, out_celsius))
                {
                    best = rank;
                    break;
                }
            }
            if (best == 0)
            {
                break;
            }
        }
        closedir(zones);
        if (best != type_count)
        {
            return true;
        }
    }
    return ReadThermalValue("/sys/class/thermal/thermal_zone0/temp", out_celsius);
}

inline uint32 SysconfCpuValue(int option)
{
    const long value = sysconf(option);
    return value > 0 && static_cast<uint64>(value) <= UINT32_MAX ? static_cast<uint32>(value) : 0;
}

inline uint32 ReadLogicalCpuCount()
{
    return SysconfCpuValue(_SC_NPROCESSORS_ONLN);
}

inline bool ParseMemInfo(FILE* file, MemoryInfo& info)
{
    uint64 total = 0;
    uint64 available = 0;
    uint64 free_kib = 0;
    uint64 buffers = 0;
    uint64 cached = 0;
    bool has_available = false;
    char line[128];
    while (std::fgets(line, sizeof(line), file) != nullptr)
    {
        char name[16] = {};
        char unit[4] = {};
        unsigned long long value = 0;
        if (std::sscanf(line, "%15s %llu %3s", name, &value, unit) != 3 || std::strcmp(unit, "kB") != 0)
        {
            continue;
        }
        if (std::strcmp(name, "MemTotal:") == 0)
        {
            total = value;
        }
        else if (std::strcmp(name, "MemAvailable:") == 0)
        {
            available = value;
            has_available = true;
        }
        else if (std::strcmp(name, "MemFree:") == 0)
        {
            free_kib = value;
        }
        else if (std::strcmp(name, "Buffers:") == 0)
        {
            buffers = value;
        }
        else if (std::strcmp(name, "Cached:") == 0)
        {
            cached = value;
        }
    }
    const uint64 bytes_per_kib = 1024;
    if (total == 0 || total > UINT64_MAX / bytes_per_kib || std::ferror(file) != 0)
    {
        return false;
    }
    if (!has_available)
    {
        const uint64 estimates[] = {free_kib, buffers, cached};
        for (const uint64 estimate : estimates)
        {
            available += estimate > total - available ? total - available : estimate;
        }
    }
    if (available > total)
    {
        available = total;
    }
    info = MemoryInfo{total * bytes_per_kib, available * bytes_per_kib};
    return true;
}

inline bool ReadMemoryInfo(MemoryInfo& info)
{
    FILE* file = std::fopen("/proc/meminfo", "r");
    if (file == nullptr)
    {
        return false;
    }
    const bool success = ParseMemInfo(file, info);
    std::fclose(file);
    return success;
}

inline uint32 ReadCacheLineSize()
{
    FILE* file = std::fopen("/sys/devices/system/cpu/cpu0/cache/index0/coherency_line_size", "r");
    if (file != nullptr)
    {
        unsigned long long value = 0;
        const int fields = std::fscanf(file, "%llu", &value);
        std::fclose(file);
        if (fields == 1 && value != 0 && value <= UINT32_MAX)
        {
            return static_cast<uint32>(value);
        }
    }
#ifdef _SC_LEVEL1_DCACHE_LINESIZE
    return SysconfCpuValue(_SC_LEVEL1_DCACHE_LINESIZE);
#else
    return 0;
#endif
}

}
}

#endif
