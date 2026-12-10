#ifndef COMM_DETAIL_CPUINFO_MACOS_H
#define COMM_DETAIL_CPUINFO_MACOS_H

#include <cstddef>
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <sys/sysctl.h>

namespace comm
{
namespace detail
{

class CpuInfoHostPort
{
public:
    CpuInfoHostPort() : m_port(mach_host_self())
    {
    }

    ~CpuInfoHostPort()
    {
        if (MACH_PORT_VALID(m_port))
        {
            mach_port_deallocate(mach_task_self(), m_port);
        }
    }

    CpuInfoHostPort(const CpuInfoHostPort&) = delete;
    CpuInfoHostPort& operator=(const CpuInfoHostPort&) = delete;

    mach_port_t Get() const
    {
        return m_port;
    }

private:
    mach_port_t m_port;
};

inline bool ReadCpuTimes(CpuTimes& times)
{
    const CpuInfoHostPort host;
    host_cpu_load_info_data_t info = {};
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (!MACH_PORT_VALID(host.Get()) ||
        host_statistics(host.Get(), HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&info), &count) != KERN_SUCCESS ||
        count != HOST_CPU_LOAD_INFO_COUNT)
    {
        return false;
    }
    const uint64 idle = info.cpu_ticks[CPU_STATE_IDLE];
    const uint64 total = idle + info.cpu_ticks[CPU_STATE_USER] +
        info.cpu_ticks[CPU_STATE_SYSTEM] + info.cpu_ticks[CPU_STATE_NICE];
    times = CpuTimes{idle, total, 0};
    return true;
}

template <typename T>
inline bool ReadCpuInfoSysctl(const char* name, T& out)
{
    std::size_t size = sizeof(out);
    return sysctlbyname(name, &out, &size, nullptr, 0) == 0 && size == sizeof(out);
}

inline uint32 ReadLogicalCpuCount()
{
    uint32 count = 0;
    return ReadCpuInfoSysctl("hw.logicalcpu", count) ? count : 0;
}

inline bool ReadMemoryInfo(MemoryInfo& info)
{
    uint64 total_bytes = 0;
    if (!ReadCpuInfoSysctl("hw.memsize", total_bytes) || total_bytes == 0)
    {
        return false;
    }
    const CpuInfoHostPort host;
    vm_statistics64_data_t stats = {};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page_size = 0;
    // Older kernels can return an earlier revision containing the same initial counters.
    const std::size_t required_bytes = offsetof(vm_statistics64_data_t, inactive_count) + sizeof(stats.inactive_count);
    if (!MACH_PORT_VALID(host.Get()) ||
        host_statistics64(host.Get(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) != KERN_SUCCESS ||
        count < (required_bytes + sizeof(integer_t) - 1) / sizeof(integer_t) ||
        host_page_size(host.Get(), &page_size) != KERN_SUCCESS || page_size == 0)
    {
        return false;
    }
    // Darwin already includes speculative pages in free_count.
    const uint64 pages = static_cast<uint64>(stats.free_count) + stats.inactive_count;
    const uint64 available = pages > total_bytes / page_size ? total_bytes : pages * page_size;
    info = MemoryInfo{total_bytes, available};
    return true;
}

inline uint32 ReadCacheLineSize()
{
    uint64 size = 0;
    if (ReadCpuInfoSysctl("hw.cachelinesize", size))
    {
        return size <= UINT32_MAX ? static_cast<uint32>(size) : 0;
    }
    uint32 small_size = 0;
    return ReadCpuInfoSysctl("hw.cachelinesize", small_size) ? small_size : 0;
}

}
}

#endif
