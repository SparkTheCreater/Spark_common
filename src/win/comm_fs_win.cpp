#include "comm_fs.h"
#include "win/win_utf8.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cwchar>
#include <limits>
#include <memory>

namespace comm
{
namespace
{
using win_detail::Utf8ToWide;
using win_detail::WideToUtf8;

bool Result(ErrorCode code, ErrorCode* out_err)
{
    SetError(out_err, code);
    return code == ErrorCode::kOk;
}

bool WidePath(const std::string& path, std::wstring& out, ErrorCode* out_err)
{
    if (path.empty() || path.find('\0') != std::string::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Utf8ToWide(path, out, out_err);
}

class Handle
{
public:
    explicit Handle(HANDLE handle) : handle_(handle)
    {
    }

    ~Handle()
    {
        Close();
    }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    HANDLE Get() const
    {
        return handle_;
    }

    ErrorCode Close()
    {
        const HANDLE handle = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        return handle != INVALID_HANDLE_VALUE && !CloseHandle(handle) ? LastSystemError()
                                                                      : ErrorCode::kOk;
    }

private:
    HANDLE handle_;
};

class Search
{
public:
    explicit Search(HANDLE handle) : handle_(handle)
    {
    }

    ~Search()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
        {
            FindClose(handle_);
        }
    }

    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;

    HANDLE Get() const
    {
        return handle_;
    }

private:
    HANDLE handle_;
};

bool DotEntry(const wchar_t* name)
{
    return std::wcscmp(name, L".") == 0 || std::wcscmp(name, L"..") == 0;
}

std::wstring Child(const std::wstring& path, const wchar_t* name)
{
    const bool joined = path.back() == L'\\' || path.back() == L'/' ||
                        (path.size() == 2 && path[1] == L':');
    return joined ? path + name : path + L'\\' + name;
}

FileType TypeOf(DWORD attributes)
{
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        return FileType::kSymlink;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        return FileType::kDirectory;
    }
    return (attributes & FILE_ATTRIBUTE_DEVICE) != 0 ? FileType::kOther : FileType::kRegular;
}

uint64 JoinWords(DWORD high, DWORD low)
{
    return (static_cast<uint64>(high) << 32) | low;
}

int64 UnixTime(const FILETIME& time)
{
    const uint64 ticks_per_second = 10000000;
    const int64 epoch_offset_seconds = 11644473600LL;
    return static_cast<int64>(JoinWords(time.dwHighDateTime, time.dwLowDateTime) / ticks_per_second)
           - epoch_offset_seconds;
}

bool Grow(std::wstring& buffer, DWORD needed, ErrorCode* out_err)
{
    const size_t limit = std::min(buffer.max_size(),
                                  static_cast<size_t>(std::numeric_limits<DWORD>::max()));
    const size_t doubled = buffer.size() > limit / 2 ? limit : buffer.size() * 2;
    const size_t capacity = std::max(static_cast<size_t>(needed), doubled);
    if (capacity > limit || capacity <= buffer.size())
    {
        return Result(ErrorCode::kOverflow, out_err);
    }
    buffer.resize(capacity);
    return true;
}

bool FullPath(const std::wstring& path, std::wstring& out, ErrorCode* out_err)
{
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        const DWORD count = GetFullPathNameW(path.c_str(), static_cast<DWORD>(buffer.size()),
                                            &buffer[0], nullptr);
        if (count == 0)
        {
            return Result(LastSystemError(), out_err);
        }
        if (count < buffer.size())
        {
            buffer.resize(count);
            out.swap(buffer);
            return Result(ErrorCode::kOk, out_err);
        }
        if (!Grow(buffer, count, out_err))
        {
            return false;
        }
    }
}

// Only drive and UNC filesystem names are accepted for recursive operations.
// Device namespaces and incomplete UNC roots have no removable child path.
size_t RootEnd(const std::wstring& path)
{
    size_t drive = 0;
    size_t server = 0;
    if (path.compare(0, 4, L"\\\\?\\") == 0)
    {
        drive = 4;
        if (path.size() >= 8 && _wcsnicmp(path.c_str() + 4, L"UNC\\", 4) == 0)
        {
            server = 8;
        }
    }
    else if (path.compare(0, 2, L"\\\\") == 0)
    {
        if (path.compare(0, 4, L"\\\\.\\") == 0)
        {
            return 0;
        }
        server = 2;
    }
    if (server != 0)
    {
        const size_t split = path.find(L'\\', server);
        if (split == std::wstring::npos || split == server || split + 1 == path.size() ||
            path[split + 1] == L'\\')
        {
            return 0;
        }
        const size_t end = path.find(L'\\', split + 1);
        return end == std::wstring::npos ? path.size() : end + 1;
    }
    if (path.size() >= drive + 3 && path[drive + 1] == L':' && path[drive + 2] == L'\\' &&
        ((path[drive] >= L'A' && path[drive] <= L'Z') ||
         (path[drive] >= L'a' && path[drive] <= L'z')))
    {
        return drive + 3;
    }
    return 0;
}

bool Missing(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

template <typename Visitor>
ErrorCode VisitDir(const std::wstring& path, const Visitor& visit)
{
    WIN32_FIND_DATAW entry = {};
    Search search(FindFirstFileW(Child(path, L"*").c_str(), &entry));
    if (search.Get() == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND)
        {
            const DWORD attributes = GetFileAttributesW(path.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                return ErrorCode::kOk;
            }
        }
        return MapSystemError(static_cast<int32>(error));
    }
    do
    {
        if (!DotEntry(entry.cFileName))
        {
            const ErrorCode error = visit(entry);
            if (error != ErrorCode::kOk)
            {
                return error;
            }
        }
    }
    while (FindNextFileW(search.Get(), &entry));
    const DWORD error = GetLastError();
    return error == ERROR_NO_MORE_FILES ? ErrorCode::kOk : MapSystemError(static_cast<int32>(error));
}

ErrorCode RemoveTree(const std::wstring& path, DWORD attributes);

ErrorCode RemoveChildren(HANDLE directory, const std::wstring& path)
{
    struct alignas(FILE_ID_BOTH_DIR_INFO) Buffer
    {
        unsigned char bytes[16384];
    };
    const std::unique_ptr<Buffer> buffer(new Buffer);
    FILE_INFO_BY_HANDLE_CLASS info_class = FileIdBothDirectoryRestartInfo;
    for (;;)
    {
        if (!GetFileInformationByHandleEx(directory, info_class, buffer->bytes,
                                        static_cast<DWORD>(sizeof(buffer->bytes))))
        {
            const DWORD error = GetLastError();
            return error == ERROR_NO_MORE_FILES || error == ERROR_FILE_NOT_FOUND
                ? ErrorCode::kOk : MapSystemError(static_cast<int32>(error));
        }
        info_class = FileIdBothDirectoryInfo;
        size_t offset = 0;
        for (;;)
        {
            const auto* entry = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buffer->bytes + offset);
            const std::wstring name(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
            if (!DotEntry(name.c_str()))
            {
                const ErrorCode error = RemoveTree(Child(path, name.c_str()), entry->FileAttributes);
                if (error != ErrorCode::kOk)
                {
                    return error;
                }
            }
            if (entry->NextEntryOffset == 0)
            {
                break;
            }
            offset += entry->NextEntryOffset;
        }
    }
}

ErrorCode RemoveTree(const std::wstring& path, DWORD attributes)
{
    // FILE_LIST_DIRECTORY is FILE_READ_DATA on a file; request it only for directories.
    const bool list_directory = TypeOf(attributes) == FileType::kDirectory;
    const DWORD access = DELETE | FILE_READ_ATTRIBUTES | (list_directory ? FILE_LIST_DIRECTORY : 0);
    // Pin the opened directory against renaming and open reparse points as leaves.
    Handle handle(CreateFileW(path.c_str(), access, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (handle.Get() == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return Missing(error) ? ErrorCode::kOk : MapSystemError(static_cast<int32>(error));
    }
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(handle.Get(), &info))
    {
        return LastSystemError();
    }
    const bool is_directory = TypeOf(info.dwFileAttributes) == FileType::kDirectory;
    if (is_directory != list_directory)
    {
        // The type changed before open; retrying the operation gets fresh attributes.
        return ErrorCode::kBusy;
    }
    if (is_directory)
    {
        const ErrorCode error = RemoveChildren(handle.Get(), path);
        if (error != ErrorCode::kOk)
        {
            return error;
        }
    }
    FILE_DISPOSITION_INFO disposition = {};
    disposition.DeleteFile = TRUE;
    if (!SetFileInformationByHandle(handle.Get(), FileDispositionInfo, &disposition,
                                    static_cast<DWORD>(sizeof(disposition))))
    {
        return LastSystemError();
    }
    return handle.Close();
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

ErrorCode WriteContents(HANDLE file, const void* input, size_t size, bool sync)
{
    const char* data = static_cast<const char*>(input);
    while (size != 0)
    {
        const DWORD block = static_cast<DWORD>(std::min(size, size_t(65536)));
        DWORD written = 0;
        if (!WriteFile(file, data, block, &written, nullptr))
        {
            return LastSystemError();
        }
        if (written == 0)
        {
            return ErrorCode::kIoError;
        }
        data += written;
        size -= written;
    }
    // WriteFile has no stdio buffer to flush.
    return sync && !FlushFileBuffers(file) ? LastSystemError() : ErrorCode::kOk;
}

bool MoveReplace(const std::wstring& source, const std::wstring& target)
{
    return MoveFileExW(source.c_str(), target.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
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
    std::wstring wide;
    if (!WidePath(path, wide, out_err))
    {
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA info = {};
    if (!GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &info))
    {
        return Result(LastSystemError(), out_err);
    }
    const FileType type = TypeOf(info.dwFileAttributes);
    const FileStat result = {type, JoinWords(info.nFileSizeHigh, info.nFileSizeLow),
                             UnixTime(info.ftLastWriteTime), UnixTime(info.ftCreationTime),
                             type != FileType::kSymlink,
                             type != FileType::kSymlink &&
                                 (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) == 0};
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
    std::wstring wide;
    return WidePath(path, wide, out_err) &&
           Result(CreateDirectoryW(wide.c_str(), nullptr) ? ErrorCode::kOk : LastSystemError(),
                  out_err);
}

bool FileSystem::CreateDirs(const std::string& path, ErrorCode* out_err)
{
    std::wstring wide;
    std::wstring target;
    if (!WidePath(path, wide, out_err) || !FullPath(wide, target, out_err))
    {
        return false;
    }
    const size_t root = RootEnd(target);
    if (root == 0)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    while (target.size() > root && target.back() == L'\\')
    {
        target.pop_back();
    }
    for (size_t end = target.find(L'\\', root);;)
    {
        const std::wstring part = target.substr(0, end);
        if (part.size() == root || !CreateDirectoryW(part.c_str(), nullptr))
        {
            const DWORD error = part.size() == root ? ERROR_ALREADY_EXISTS : GetLastError();
            if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
            {
                return Result(MapSystemError(static_cast<int32>(error)), out_err);
            }
            const DWORD attributes = GetFileAttributesW(part.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES)
            {
                return Result(LastSystemError(), out_err);
            }
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                return Result(ErrorCode::kNotDirectory, out_err);
            }
        }
        if (end == std::wstring::npos)
        {
            return Result(ErrorCode::kOk, out_err);
        }
        end = target.find(L'\\', end + 1);
    }
}

bool FileSystem::Remove(const std::string& path, ErrorCode* out_err)
{
    std::wstring wide;
    if (!WidePath(path, wide, out_err))
    {
        return false;
    }
    const DWORD attributes = GetFileAttributesW(wide.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return Result(LastSystemError(), out_err);
    }
    const BOOL removed = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        ? RemoveDirectoryW(wide.c_str()) : DeleteFileW(wide.c_str());
    return Result(removed ? ErrorCode::kOk : LastSystemError(), out_err);
}

bool FileSystem::RemoveAll(const std::string& path, ErrorCode* out_err)
{
    std::wstring wide;
    std::wstring target;
    if (!WidePath(path, wide, out_err))
    {
        return false;
    }
    const size_t last = wide.find_last_not_of(L"/\\");
    if (last == std::wstring::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    wide.resize(last + 1);
    const size_t slash = wide.find_last_of(L"/\\");
    const size_t drive = wide.size() >= 2 && wide[1] == L':' ? 2 : 0;
    const size_t leaf = slash == std::wstring::npos ? drive : slash + 1;
    if (wide.find_first_not_of(L". ", leaf) == std::wstring::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    if (!FullPath(wide, target, out_err))
    {
        return false;
    }
    const size_t root = RootEnd(target);
    if (root == 0 || root >= target.size())
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    for (size_t start = root; start < target.size();)
    {
        const size_t end = target.find(L'\\', start);
        const auto part = target.substr(start, end == std::wstring::npos ? end : end - start);
        if (part.find_first_not_of(L". ") == std::wstring::npos ||
            part.find_first_of(L"/:*?") != std::wstring::npos)
        {
            return Result(ErrorCode::kInvalidArg, out_err);
        }
        if (end == std::wstring::npos)
        {
            break;
        }
        start = end + 1;
    }
    // Keep enumerated names verbatim, including names with trailing periods or spaces.
    if (target.compare(0, 4, L"\\\\?\\") != 0)
    {
        target = target.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + target.substr(2)
                                                      : L"\\\\?\\" + target;
    }
    const DWORD attributes = GetFileAttributesW(target.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return Result(Missing(error) ? ErrorCode::kOk : MapSystemError(static_cast<int32>(error)),
                      out_err);
    }
    return Result(RemoveTree(target, attributes), out_err);
}

bool FileSystem::Rename(const std::string& from, const std::string& to, ErrorCode* out_err)
{
    std::wstring source;
    std::wstring target;
    return WidePath(from, source, out_err) && WidePath(to, target, out_err) &&
           Result(MoveReplace(source, target) ? ErrorCode::kOk : LastSystemError(), out_err);
}

bool FileSystem::Copy(const std::string& from, const std::string& to, bool overwrite,
                      ErrorCode* out_err)
{
    std::wstring source;
    std::wstring target;
    return WidePath(from, source, out_err) && WidePath(to, target, out_err) &&
           Result(CopyFileW(source.c_str(), target.c_str(), overwrite ? FALSE : TRUE)
                  ? ErrorCode::kOk : LastSystemError(), out_err);
}

bool FileSystem::ListDir(const std::string& path, std::vector<DirEntry>& out_entries,
                         ErrorCode* out_err)
{
    std::wstring wide;
    if (!WidePath(path, wide, out_err))
    {
        return false;
    }
    const std::string prefix = Path::IsSeparator(path.back()) || (path.size() == 2 && path[1] == ':')
        ? path : path + '\\';
    std::vector<DirEntry> entries;
    const ErrorCode error = VisitDir(wide, [&prefix, &entries](const WIN32_FIND_DATAW& entry)
    {
        ErrorCode conversion_error;
        std::string name;
        if (!WideToUtf8(entry.cFileName, name, &conversion_error))
        {
            return conversion_error;
        }
        entries.push_back({name, prefix + name, TypeOf(entry.dwFileAttributes)});
        return ErrorCode::kOk;
    });
    if (error == ErrorCode::kOk)
    {
        out_entries.swap(entries);
    }
    return Result(error, out_err);
}

bool FileSystem::CurrentDir(std::string& out_path, ErrorCode* out_err)
{
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        const DWORD count = GetCurrentDirectoryW(static_cast<DWORD>(buffer.size()), &buffer[0]);
        if (count == 0)
        {
            return Result(LastSystemError(), out_err);
        }
        if (count < buffer.size())
        {
            buffer.resize(count);
            return WideToUtf8(buffer, out_path, out_err);
        }
        if (!Grow(buffer, count, out_err))
        {
            return false;
        }
    }
}

bool FileSystem::TempDir(std::string& out_path, ErrorCode* out_err)
{
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        const DWORD count = GetTempPathW(static_cast<DWORD>(buffer.size()), &buffer[0]);
        if (count == 0)
        {
            return Result(LastSystemError(), out_err);
        }
        if (count < buffer.size())
        {
            buffer.resize(count);
            return WideToUtf8(buffer, out_path, out_err);
        }
        if (!Grow(buffer, count, out_err))
        {
            return false;
        }
    }
}

bool FileSystem::ExecutablePath(std::string& out_path, ErrorCode* out_err)
{
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        const DWORD count = GetModuleFileNameW(nullptr, &buffer[0], static_cast<DWORD>(buffer.size()));
        if (count == 0)
        {
            return Result(LastSystemError(), out_err);
        }
        if (count < buffer.size())
        {
            buffer.resize(count);
            return WideToUtf8(buffer, out_path, out_err);
        }
        if (!Grow(buffer, count, out_err))
        {
            return false;
        }
    }
}

bool FileSystem::ExecutableDir(std::string& out_path, ErrorCode* out_err)
{
    std::string path;
    if (!ExecutablePath(path, out_err))
    {
        return false;
    }
    std::wstring wide;
    if (!Utf8ToWide(path, wide, out_err))
    {
        return false;
    }
    const size_t slash = wide.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    const bool drive_root = slash > 0 && wide[slash - 1] == L':';
    wide.resize(drive_root ? slash + 1 : slash);
    return WideToUtf8(wide, out_path, out_err);
}

std::FILE* FileSystem::FopenUtf8(const std::string& path, const char* mode, ErrorCode* out_err)
{
    std::wstring wide;
    if (mode == nullptr || mode[0] == '\0')
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return nullptr;
    }
    std::wstring wide_mode;
    if (!WidePath(path, wide, out_err) || !Utf8ToWide(mode, wide_mode, out_err))
    {
        return nullptr;
    }
    std::FILE* file = nullptr;
    const errno_t error = _wfopen_s(&file, wide.c_str(), wide_mode.c_str());
    SetError(out_err, MapErrno(error));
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
    if (data == nullptr && size != 0)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    std::wstring wide;
    if (!WidePath(path, wide, out_err))
    {
        return false;
    }
    if (!atomic)
    {
        Handle file(CreateFileW(wide.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.Get() == INVALID_HANDLE_VALUE)
        {
            return Result(LastSystemError(), out_err);
        }
        const ErrorCode error = WriteContents(file.Get(), data, size, false);
        const ErrorCode closed = file.Close();
        return Result(error == ErrorCode::kOk ? closed : error, out_err);
    }
    std::wstring target;
    if (!FullPath(wide, target, out_err))
    {
        return false;
    }
    const size_t slash = target.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash + 1 == target.size())
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    const std::wstring parent = target.substr(0, slash + 1);
    static std::atomic<uint64> sequence(0);
    for (;;)
    {
        const uint64 id = sequence.fetch_add(1, std::memory_order_relaxed);
        const std::wstring temp = parent + L".comm-write-" + std::to_wstring(GetCurrentProcessId())
                                  + L"-" + std::to_wstring(id);
        Handle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.Get() == INVALID_HANDLE_VALUE)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
            {
                continue;
            }
            return Result(MapSystemError(static_cast<int32>(error)), out_err);
        }
        ErrorCode error = WriteContents(file.Get(), data, size, true);
        const ErrorCode closed = file.Close();
        if (error == ErrorCode::kOk)
        {
            error = closed;
        }
        if (error == ErrorCode::kOk && !MoveReplace(temp, target))
        {
            error = LastSystemError();
        }
        if (error != ErrorCode::kOk)
        {
            DeleteFileW(temp.c_str());
        }
        return Result(error, out_err);
    }
}

bool FileSystem::WriteAllText(const std::string& path, const std::string& text, bool atomic,
                              ErrorCode* out_err)
{
    return WriteAllBytes(path, text.data(), text.size(), atomic, out_err);
}
}
