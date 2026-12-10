#include "comm_fs.h"

#include <cerrno>
#include <cstdlib>
#include <memory>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace comm
{
namespace
{
bool Result(ErrorCode code, ErrorCode* out_err)
{
    SetError(out_err, code);
    return code == ErrorCode::kOk;
}

bool ValidPath(const std::string& path)
{
    return !path.empty() && path.find('\0') == std::string::npos;
}

FileType TypeOf(mode_t mode)
{
    if (S_ISREG(mode))
    {
        return FileType::kRegular;
    }
    if (S_ISDIR(mode))
    {
        return FileType::kDirectory;
    }
    return S_ISLNK(mode) ? FileType::kSymlink : FileType::kOther;
}

std::string TrimTrailingSlashes(const std::string& path)
{
    const size_t last = path.find_last_not_of('/');
    return last == std::string::npos ? "/" : path.substr(0, last + 1);
}

std::string Parent(const std::string& path)
{
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? "." : path.substr(0, slash + 1);
}

std::string Child(const std::string& path, const char* name)
{
    return path.back() == '/' ? path + name : path + '/' + name;
}

bool DotEntry(const char* name)
{
    return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

class Fd
{
public:
    explicit Fd(int fd) : fd_(fd)
    {
    }

    ~Fd()
    {
        Close();
    }

    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;

    int Get() const
    {
        return fd_;
    }

    ErrorCode Close()
    {
        const int fd = fd_;
        fd_ = -1;
        return fd >= 0 && close(fd) != 0 ? MapErrno(errno) : ErrorCode::kOk;
    }

private:
    int fd_;
};

struct DirCloser
{
    void operator()(DIR* dir) const
    {
        closedir(dir);
    }
};

using Dir = std::unique_ptr<DIR, DirCloser>;

bool SameFile(const struct stat& lhs, const struct stat& rhs)
{
    return lhs.st_dev == rhs.st_dev && lhs.st_ino == rhs.st_ino;
}

ErrorCode RemoveTreeAt(int parent, const char* name, const struct stat& root)
{
    struct stat target = {};
    if (fstatat(parent, name, &target, AT_SYMLINK_NOFOLLOW) != 0)
    {
        return errno == ENOENT ? ErrorCode::kOk : MapErrno(errno);
    }
    if (!S_ISDIR(target.st_mode))
    {
        return unlinkat(parent, name, 0) == 0 || errno == ENOENT
            ? ErrorCode::kOk : MapErrno(errno);
    }
    if (SameFile(target, root))
    {
        return ErrorCode::kInvalidArg;
    }

    // The fd pins the directory and O_NOFOLLOW rejects a swapped-in symlink.
    const int fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
    {
        return errno == ENOENT ? ErrorCode::kOk : MapErrno(errno);
    }
    Dir dir(fdopendir(fd));
    if (!dir)
    {
        const ErrorCode error = MapErrno(errno);
        close(fd);
        return error;
    }
    struct stat opened = {};
    if (fstat(fd, &opened) != 0)
    {
        return MapErrno(errno);
    }
    if (!SameFile(opened, target))
    {
        return ErrorCode::kBusy;
    }

    for (;;)
    {
        errno = 0;
        const dirent* entry = readdir(dir.get());
        if (entry == nullptr)
        {
            if (errno != 0)
            {
                return MapErrno(errno);
            }
            break;
        }
        if (!DotEntry(entry->d_name))
        {
            const ErrorCode error = RemoveTreeAt(fd, entry->d_name, root);
            if (error != ErrorCode::kOk)
            {
                return error;
            }
        }
    }
    if (fstatat(parent, name, &target, AT_SYMLINK_NOFOLLOW) != 0)
    {
        return errno == ENOENT ? ErrorCode::kOk : MapErrno(errno);
    }
    if (!SameFile(target, opened))
    {
        return ErrorCode::kBusy;
    }
    return unlinkat(parent, name, AT_REMOVEDIR) == 0 || errno == ENOENT
        ? ErrorCode::kOk : MapErrno(errno);
}

ErrorCode CloseStream(std::FILE* file, ErrorCode prior)
{
    if (std::fclose(file) != 0 && prior == ErrorCode::kOk)
    {
        return MapErrno(errno);
    }
    return prior;
}

template <typename Container>
bool ReadAll(const std::string& path, Container& out, ErrorCode* out_err)
{
    std::FILE* file = FileSystem::FopenUtf8(path, "rb", out_err);
    if (file == nullptr)
    {
        return false;
    }
    Container data;
    typename Container::value_type buffer[16384];
    ErrorCode error = ErrorCode::kOk;
    for (;;)
    {
        errno = 0;
        const size_t count = std::fread(buffer, 1, sizeof(buffer), file);
        if (count < sizeof(buffer) && std::ferror(file))
        {
            error = errno == 0 ? ErrorCode::kIoError : MapErrno(errno);
            break;
        }
        if (count > data.max_size() - data.size())
        {
            error = ErrorCode::kOverflow;
            break;
        }
        data.insert(data.end(), buffer, buffer + count);
        if (count < sizeof(buffer))
        {
            break;
        }
    }
    error = CloseStream(file, error);
    if (error == ErrorCode::kOk)
    {
        out.swap(data);
    }
    return Result(error, out_err);
}

ErrorCode WriteStream(std::FILE* file, const void* data, size_t size, bool sync)
{
    errno = 0;
    if ((size != 0 && std::fwrite(data, 1, size, file) != size) || std::fflush(file) != 0)
    {
        return errno == 0 ? ErrorCode::kIoError : MapErrno(errno);
    }
    if (sync)
    {
        int status;
        do
        {
            status = fsync(fileno(file));
        }
        while (status < 0 && errno == EINTR);
        if (status != 0)
        {
            return MapErrno(errno);
        }
    }
    return ErrorCode::kOk;
}

ErrorCode CopyContents(int source, int destination)
{
    char buffer[65536];
    for (;;)
    {
        const ssize_t count = read(source, buffer, sizeof(buffer));
        if (count == 0)
        {
            return ErrorCode::kOk;
        }
        if (count < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return MapErrno(errno);
        }
        for (ssize_t offset = 0; offset < count;)
        {
            const ssize_t written = write(destination, buffer + offset,
                                          static_cast<size_t>(count - offset));
            if (written > 0)
            {
                offset += written;
            }
            else if (written == 0 || errno != EINTR)
            {
                return written == 0 ? ErrorCode::kIoError : MapErrno(errno);
            }
        }
    }
}
}

bool FileSystem::Exists(const std::string& path, ErrorCode* out_err)
{
    FileStat info;
    return Stat(path, info, out_err);
}

bool FileSystem::IsFile(const std::string& path, ErrorCode* out_err)
{
    FileStat info;
    return Stat(path, info, out_err) && info.type == FileType::kRegular;
}

bool FileSystem::IsDir(const std::string& path, ErrorCode* out_err)
{
    FileStat info;
    return Stat(path, info, out_err) && info.type == FileType::kDirectory;
}

bool FileSystem::Stat(const std::string& path, FileStat& out_stat, ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    struct stat info = {};
    if (lstat(path.c_str(), &info) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    const bool link = S_ISLNK(info.st_mode);
    const FileStat result = {TypeOf(info.st_mode), static_cast<uint64>(info.st_size),
                             static_cast<int64>(info.st_mtime), static_cast<int64>(info.st_ctime),
                             !link && access(path.c_str(), R_OK) == 0,
                             !link && access(path.c_str(), W_OK) == 0};
    out_stat = result;
    return Result(ErrorCode::kOk, out_err);
}

bool FileSystem::FileSize(const std::string& path, uint64& out_size, ErrorCode* out_err)
{
    FileStat info;
    if (!Stat(path, info, out_err))
    {
        return false;
    }
    if (info.type != FileType::kRegular)
    {
        return Result(info.type == FileType::kDirectory ? ErrorCode::kIsDirectory
                                                        : ErrorCode::kInvalidArg, out_err);
    }
    out_size = info.size_bytes;
    return true;
}

bool FileSystem::CreateDir(const std::string& path, ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Result(mkdir(path.c_str(), 0777) == 0 ? ErrorCode::kOk : MapErrno(errno), out_err);
}

bool FileSystem::CreateDirs(const std::string& path, ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    const std::string target = TrimTrailingSlashes(path);
    for (size_t end = target.find('/', target.find_first_not_of('/'));;)
    {
        const std::string part = target.substr(0, end);
        if (mkdir(part.c_str(), 0777) != 0)
        {
            const int error = errno;
            if (error != EEXIST)
            {
                return Result(MapErrno(error), out_err);
            }
            struct stat info = {};
            if (stat(part.c_str(), &info) != 0)
            {
                return Result(MapErrno(errno), out_err);
            }
            if (!S_ISDIR(info.st_mode))
            {
                return Result(ErrorCode::kNotDirectory, out_err);
            }
        }
        if (end == std::string::npos)
        {
            return Result(ErrorCode::kOk, out_err);
        }
        end = target.find('/', target.find_first_not_of('/', end));
    }
}

bool FileSystem::Remove(const std::string& path, ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Result(std::remove(path.c_str()) == 0 ? ErrorCode::kOk : MapErrno(errno), out_err);
}

bool FileSystem::RemoveAll(const std::string& path, ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    const std::string target = TrimTrailingSlashes(path);
    const size_t slash = target.rfind('/');
    const std::string name = slash == std::string::npos ? target : target.substr(slash + 1);
    if (name.empty() || DotEntry(name.c_str()))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    Fd parent(open(Parent(target).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (parent.Get() < 0)
    {
        return Result(errno == ENOENT ? ErrorCode::kOk : MapErrno(errno), out_err);
    }
    struct stat root = {};
    if (stat("/", &root) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    return Result(RemoveTreeAt(parent.Get(), name.c_str(), root), out_err);
}

bool FileSystem::Rename(const std::string& from, const std::string& to, ErrorCode* out_err)
{
    if (!ValidPath(from) || !ValidPath(to))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Result(std::rename(from.c_str(), to.c_str()) == 0 ? ErrorCode::kOk : MapErrno(errno),
                  out_err);
}

bool FileSystem::Copy(const std::string& from, const std::string& to, bool overwrite,
                      ErrorCode* out_err)
{
    if (!ValidPath(from) || !ValidPath(to))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    Fd source(open(from.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (source.Get() < 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    struct stat source_info = {};
    if (fstat(source.Get(), &source_info) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    if (!S_ISREG(source_info.st_mode))
    {
        return Result(S_ISDIR(source_info.st_mode) ? ErrorCode::kIsDirectory
                                                  : ErrorCode::kInvalidArg, out_err);
    }
    const int flags = O_WRONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC | (overwrite ? 0 : O_EXCL);
    Fd destination(open(to.c_str(), flags, 0666));
    if (destination.Get() < 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    struct stat dest_info = {};
    if (fstat(destination.Get(), &dest_info) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    if (!S_ISREG(dest_info.st_mode) || SameFile(source_info, dest_info))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    if (ftruncate(destination.Get(), 0) != 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    const ErrorCode error = CopyContents(source.Get(), destination.Get());
    const ErrorCode closed = destination.Close();
    return Result(error == ErrorCode::kOk ? closed : error, out_err);
}

bool FileSystem::ListDir(const std::string& path, std::vector<DirEntry>& out_entries,
                         ErrorCode* out_err)
{
    if (!ValidPath(path))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    Dir dir(opendir(path.c_str()));
    if (!dir)
    {
        return Result(MapErrno(errno), out_err);
    }
    std::vector<DirEntry> entries;
    for (;;)
    {
        errno = 0;
        const dirent* entry = readdir(dir.get());
        if (entry == nullptr)
        {
            if (errno != 0)
            {
                return Result(MapErrno(errno), out_err);
            }
            break;
        }
        if (DotEntry(entry->d_name))
        {
            continue;
        }
        struct stat info = {};
        if (fstatat(dirfd(dir.get()), entry->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0)
        {
            if (errno == ENOENT)
            {
                continue;
            }
            return Result(MapErrno(errno), out_err);
        }
        entries.push_back({entry->d_name, Child(path, entry->d_name), TypeOf(info.st_mode)});
    }
    out_entries.swap(entries);
    return Result(ErrorCode::kOk, out_err);
}

bool FileSystem::CurrentDir(std::string& out_path, ErrorCode* out_err)
{
    std::vector<char> buffer(256);
    for (;;)
    {
        if (getcwd(buffer.data(), buffer.size()) != nullptr)
        {
            out_path.assign(buffer.data());
            return Result(ErrorCode::kOk, out_err);
        }
        if (errno != ERANGE)
        {
            return Result(MapErrno(errno), out_err);
        }
        if (buffer.size() > buffer.max_size() / 2)
        {
            return Result(ErrorCode::kOverflow, out_err);
        }
        buffer.resize(buffer.size() * 2);
    }
}

bool FileSystem::TempDir(std::string& out_path, ErrorCode* out_err)
{
    const char* temp = std::getenv("TMPDIR");
    out_path = temp != nullptr && temp[0] != '\0' ? temp : "/tmp";
    return Result(ErrorCode::kOk, out_err);
}

bool FileSystem::ExecutableDir(std::string& out_path, ErrorCode* out_err)
{
    std::string path;
    if (!ExecutablePath(path, out_err))
    {
        return false;
    }
    out_path = TrimTrailingSlashes(Parent(path));
    return true;
}

std::FILE* FileSystem::FopenUtf8(const std::string& path, const char* mode, ErrorCode* out_err)
{
    if (!ValidPath(path) || mode == nullptr || mode[0] == '\0')
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return nullptr;
    }
    std::FILE* file = std::fopen(path.c_str(), mode);
    SetError(out_err, file != nullptr ? ErrorCode::kOk : MapErrno(errno));
    return file;
}

bool FileSystem::ReadAllBytes(const std::string& path, std::vector<uint8>& out_data,
                              ErrorCode* out_err)
{
    return ReadAll(path, out_data, out_err);
}

bool FileSystem::ReadAllText(const std::string& path, std::string& out_text, ErrorCode* out_err)
{
    return ReadAll(path, out_text, out_err);
}

bool FileSystem::WriteAllBytes(const std::string& path, const void* data, size_t size, bool atomic,
                               ErrorCode* out_err)
{
    if (!ValidPath(path) || (data == nullptr && size != 0))
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    if (!atomic)
    {
        std::FILE* file = FopenUtf8(path, "wb", out_err);
        return file != nullptr && Result(CloseStream(file, WriteStream(file, data, size, false)),
                                         out_err);
    }
    std::string temp = Child(Parent(path), ".comm-write-XXXXXX");
    const int fd = mkstemp(&temp[0]);
    if (fd < 0)
    {
        return Result(MapErrno(errno), out_err);
    }
    std::FILE* file = fdopen(fd, "wb");
    ErrorCode error;
    if (file == nullptr)
    {
        error = MapErrno(errno);
        close(fd);
    }
    else
    {
        error = CloseStream(file, WriteStream(file, data, size, true));
        if (error == ErrorCode::kOk && std::rename(temp.c_str(), path.c_str()) != 0)
        {
            error = MapErrno(errno);
        }
    }
    if (error != ErrorCode::kOk)
    {
        unlink(temp.c_str());
    }
    return Result(error, out_err);
}

bool FileSystem::WriteAllText(const std::string& path, const std::string& text, bool atomic,
                              ErrorCode* out_err)
{
    return WriteAllBytes(path, text.data(), text.size(), atomic, out_err);
}
}
