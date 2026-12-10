#include "comm_fs.h"

#include <cerrno>
#include <cstdlib>
#include <memory>

#include <mach-o/dyld.h>

namespace comm
{
bool FileSystem::ExecutablePath(std::string& out_path, ErrorCode* out_err)
{
    uint32_t size = 0;
    if (_NSGetExecutablePath(nullptr, &size) != -1 || size == 0)
    {
        SetError(out_err, ErrorCode::kIoError);
        return false;
    }
    std::vector<char> buffer(size);
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
    {
        SetError(out_err, ErrorCode::kIoError);
        return false;
    }
    const std::unique_ptr<char, decltype(&std::free)> resolved(
        realpath(buffer.data(), nullptr), &std::free);
    if (!resolved)
    {
        SetError(out_err, MapErrno(errno));
        return false;
    }
    out_path.assign(resolved.get());
    SetError(out_err, ErrorCode::kOk);
    return true;
}
}
