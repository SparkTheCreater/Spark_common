#include "comm_env.h"

#include <cerrno>
#include <limits>

#include <mach/mach.h>
#include <sys/sysctl.h>

namespace comm
{
namespace
{
bool Result(ErrorCode code, ErrorCode* out_err)
{
    SetError(out_err, code);
    return code == ErrorCode::kOk;
}
}

uint32 Env::ProcessorCount()
{
    int32 count = 0;
    size_t size = sizeof(count);
    if (sysctlbyname("hw.logicalcpu", &count, &size, nullptr, 0) != 0 ||
        size != sizeof(count) || count < 1)
    {
        return 1;
    }
    return static_cast<uint32>(count);
}

bool Env::TotalMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    uint64 memory = 0;
    size_t size = sizeof(memory);
    if (sysctlbyname("hw.memsize", &memory, &size, nullptr, 0) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    if (size != sizeof(memory))
    {
        return Result(ErrorCode::kIoError, out_err);
    }
    out_bytes = memory;
    return Result(ErrorCode::kOk, out_err);
}

bool Env::AvailableMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    const host_t host = mach_host_self();
    if (!MACH_PORT_VALID(host))
    {
        return Result(ErrorCode::kIoError, out_err);
    }
    vm_statistics64_data_t stats = {};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const kern_return_t stats_result = host_statistics64(host, HOST_VM_INFO64,
        reinterpret_cast<host_info64_t>(&stats), &count);
    vm_size_t page_size = 0;
    const kern_return_t size_result = host_page_size(host, &page_size);
    const kern_return_t release_result = mach_port_deallocate(mach_task_self(), host);
    if (stats_result != KERN_SUCCESS || size_result != KERN_SUCCESS ||
        release_result != KERN_SUCCESS || count < HOST_VM_INFO64_COUNT || page_size == 0)
    {
        return Result(ErrorCode::kIoError, out_err);
    }

    // Darwin's free_count already includes speculative pages.
    const uint64 available = static_cast<uint64>(stats.free_count) + stats.inactive_count;
    if (available > std::numeric_limits<uint64>::max() / page_size)
    {
        return Result(ErrorCode::kOverflow, out_err);
    }
    out_bytes = available * page_size;
    return Result(ErrorCode::kOk, out_err);
}
}
