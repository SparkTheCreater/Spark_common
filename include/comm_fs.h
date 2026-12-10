#ifndef COMM_FS_H
#define COMM_FS_H

#include "comm_error.h"
#include "comm_platform.h"

#include <cstdio>
#include <string>
#include <vector>

namespace comm
{
// Lexical helpers recognize both slash styles on every host. IsAbsolute tests
// the native convention; Normalize preserves recognized drive and UNC roots.
class Path
{
public:
    static char NativeSeparator();
    static bool IsSeparator(char ch);
    static bool IsAbsolute(const std::string& path);
    static std::string Join(const std::string& lhs, const std::string& rhs);
    static std::string Normalize(const std::string& path);
    static std::string DirName(const std::string& path);
    // A root is its own basename.
    static std::string BaseName(const std::string& path);
    static std::string Extension(const std::string& path);
};

enum class FileType : uint8
{
    kUnknown = 0,
    kRegular,
    kDirectory,
    kSymlink,
    kOther
};

struct FileStat
{
    FileType type;
    uint64 size_bytes;
    int64 mtime_sec;
    int64 ctime_sec;
    bool readable;
    bool writable;
};

struct DirEntry
{
    std::string name;
    std::string full_path;
    FileType type;
};

// Paths are UTF-8 and are interpreted by the host filesystem. On success
// out_err receives kOk; output arguments remain unchanged on failure.
class FileSystem
{
public:
    static bool Exists(const std::string& path, ErrorCode* out_err = nullptr);
    static bool IsFile(const std::string& path, ErrorCode* out_err = nullptr);
    static bool IsDir(const std::string& path, ErrorCode* out_err = nullptr);
    // Stat and directory listings describe links themselves, not their targets.
    static bool Stat(const std::string& path, FileStat& out_stat, ErrorCode* out_err = nullptr);
    static bool FileSize(const std::string& path, uint64& out_size, ErrorCode* out_err = nullptr);
    static bool CreateDir(const std::string& path, ErrorCode* out_err = nullptr);
    static bool CreateDirs(const std::string& path, ErrorCode* out_err = nullptr);
    static bool Remove(const std::string& path, ErrorCode* out_err = nullptr);
    // A missing path succeeds. Roots and terminal "."/".." are invalid.
    // Path ancestors are resolved normally; links in the tree are removed, not traversed.
    static bool RemoveAll(const std::string& path, ErrorCode* out_err = nullptr);
    static bool Rename(const std::string& from, const std::string& to,
                       ErrorCode* out_err = nullptr);
    static bool Copy(const std::string& from, const std::string& to, bool overwrite = true,
                     ErrorCode* out_err = nullptr);
    static bool ListDir(const std::string& path, std::vector<DirEntry>& out_entries,
                        ErrorCode* out_err = nullptr);
    static bool CurrentDir(std::string& out_path, ErrorCode* out_err = nullptr);
    static bool TempDir(std::string& out_path, ErrorCode* out_err = nullptr);
    static bool ExecutablePath(std::string& out_path, ErrorCode* out_err = nullptr);
    static bool ExecutableDir(std::string& out_path, ErrorCode* out_err = nullptr);
    // The returned stream belongs to the caller.
    static std::FILE* FopenUtf8(const std::string& path, const char* mode,
                               ErrorCode* out_err = nullptr);
    static bool ReadAllBytes(const std::string& path, std::vector<uint8>& out_data,
                             ErrorCode* out_err = nullptr);
    static bool ReadAllText(const std::string& path, std::string& out_text,
                            ErrorCode* out_err = nullptr);
    // Atomic writes flush and close a sibling temporary before replacement.
    // They do not promise persistence of the directory entry after power loss.
    static bool WriteAllBytes(const std::string& path, const void* data, size_t size,
                              bool atomic = false, ErrorCode* out_err = nullptr);
    static bool WriteAllText(const std::string& path, const std::string& text,
                             bool atomic = false, ErrorCode* out_err = nullptr);
};
}

#endif
