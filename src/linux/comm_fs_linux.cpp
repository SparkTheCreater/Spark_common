#include "comm_fs.h"

#include <cerrno>
#include <unistd.h>

namespace comm
{
bool FileSystem::ExecutablePath(std::string& out_path, ErrorCode* out_err)
{
    std::vector<char> buffer(256);
    for (;;)
    {
        const ssize_t count = readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (count < 0)
        {
            SetError(out_err, MapErrno(errno));
            return false;
        }
        if (static_cast<size_t>(count) < buffer.size())
        {
            out_path.assign(buffer.data(), static_cast<size_t>(count));
            SetError(out_err, ErrorCode::kOk);
            return true;
        }
        if (buffer.size() > buffer.max_size() / 2)
        {
            SetError(out_err, ErrorCode::kOverflow);
            return false;
        }
        buffer.resize(buffer.size() * 2);
    }
}
}
