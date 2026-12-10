#include "comm_fs.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error comm_fs.h must not include Windows or Winsock headers
#endif

#include "test_framework.h"

#include <chrono>

#if defined(COMM_OS_WINDOWS)
#include "win/win_utf8.h"
#elif defined(COMM_OS_POSIX)
#include <unistd.h>
#endif

using comm::DirEntry;
using comm::ErrorCode;
using comm::FileStat;
using comm::FileSystem;
using comm::FileType;
using comm::Path;

namespace
{
class TempTree
{
public:
    TempTree()
    {
        std::string base;
        if (!FileSystem::TempDir(base))
        {
            return;
        }
#if defined(COMM_OS_POSIX)
        if (!Path::IsAbsolute(base))
        {
            std::string current;
            if (!FileSystem::CurrentDir(current))
            {
                return;
            }
            base = current + '/' + base;
        }
#endif
        if (base.back() != Path::NativeSeparator())
        {
            base += Path::NativeSeparator();
        }
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string prefix = "comm-fs-" + std::to_string(now) + "-";
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            const std::string candidate = base + prefix + std::to_string(attempt);
            ErrorCode error;
            if (FileSystem::CreateDir(candidate, &error))
            {
                path = candidate;
                break;
            }
            if (error != ErrorCode::kAlreadyExists)
            {
                break;
            }
        }
    }

    ~TempTree()
    {
        if (!path.empty())
        {
            COMM_EXPECT_TRUE(FileSystem::RemoveAll(path));
        }
    }

    TempTree(const TempTree&) = delete;
    TempTree& operator=(const TempTree&) = delete;

    std::string path;
};
}

COMM_TEST(path_join_and_absolute)
{
    const std::string separator(1, Path::NativeSeparator());
    COMM_EXPECT_EQ(Path::Join("", "leaf"), "leaf");
    COMM_EXPECT_EQ(Path::Join("parent", ""), "parent");
    COMM_EXPECT_EQ(Path::Join("parent//", "leaf"), "parent" + separator + "leaf");
    COMM_EXPECT_EQ(Path::Join("parent", "leaf"), "parent" + separator + "leaf");
    COMM_EXPECT_FALSE(Path::IsAbsolute("C:leaf"));
    COMM_EXPECT_FALSE(Path::IsAbsolute(""));
    COMM_EXPECT_TRUE(Path::IsSeparator('/'));
    COMM_EXPECT_TRUE(Path::IsSeparator('\\'));
#if defined(COMM_OS_WINDOWS)
    COMM_EXPECT_TRUE(Path::IsAbsolute("C:\\leaf"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("X:/leaf"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("\\\\host\\share"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("//host/share"));
    COMM_EXPECT_FALSE(Path::IsAbsolute("/leaf"));
    COMM_EXPECT_EQ(Path::Join("parent", "X:/leaf"), "X:/leaf");
#else
    COMM_EXPECT_TRUE(Path::IsAbsolute("/leaf"));
    COMM_EXPECT_FALSE(Path::IsAbsolute("C:\\leaf"));
    COMM_EXPECT_EQ(Path::Join("parent", "/leaf"), "/leaf");
#endif
}

COMM_TEST(path_normalize_and_split)
{
    const std::string separator(1, Path::NativeSeparator());
    COMM_EXPECT_EQ(Path::Normalize("a//b/./../c/"), "a" + separator + "c");
    COMM_EXPECT_EQ(Path::Normalize("..\\a/../../b"), ".." + separator + ".." + separator + "b");
    COMM_EXPECT_EQ(Path::Normalize("/../../a//"), "/a");
    COMM_EXPECT_EQ(Path::Normalize("////.."), "/");
    COMM_EXPECT_EQ(Path::Normalize("a/.."), ".");
    COMM_EXPECT_EQ(Path::Normalize(""), "");
    COMM_EXPECT_EQ(Path::Normalize("C:\\..\\a/./.."), "C:\\");
    COMM_EXPECT_EQ(Path::Normalize("\\\\host\\share\\..\\x"), "\\\\host\\share\\x");
    COMM_EXPECT_EQ(Path::DirName("/"), "/");
    COMM_EXPECT_EQ(Path::BaseName("/"), "/");
    COMM_EXPECT_EQ(Path::DirName("leaf///"), ".");
    COMM_EXPECT_EQ(Path::DirName("dir//leaf///"), "dir");
    COMM_EXPECT_EQ(Path::DirName("C:\\leaf"), "C:\\");
    COMM_EXPECT_EQ(Path::DirName("\\\\host\\share\\leaf"), "\\\\host\\share");
    COMM_EXPECT_EQ(Path::BaseName("dir\\leaf///"), "leaf");
    COMM_EXPECT_EQ(Path::Extension(".bashrc"), "");
    COMM_EXPECT_EQ(Path::Extension("dir.d/file"), "");
    COMM_EXPECT_EQ(Path::Extension("a.tar.gz"), ".gz");
    COMM_EXPECT_EQ(Path::Extension(".."), "");
}

COMM_TEST(fs_utf8_crud_and_atomic_replace)
{
    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    ErrorCode error = ErrorCode::kError;
    const std::string dir = Path::Join(temp.path, u8"测试目录");
    const std::string nested = Path::Join(dir, "a/b");
    const std::string file = Path::Join(dir, u8"文件_中文.txt");
    const std::string copy = Path::Join(dir, "copy.txt");
    const std::string empty = Path::Join(dir, "empty.txt");
    COMM_ASSERT_TRUE(FileSystem::CreateDir(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_FALSE(FileSystem::CreateDir(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kAlreadyExists);
    COMM_ASSERT_TRUE(FileSystem::CreateDirs(nested, &error));
    COMM_EXPECT_TRUE(FileSystem::CreateDirs(nested, &error));
    COMM_EXPECT_TRUE(FileSystem::IsDir(nested));

    const std::vector<uint8> payload = {0, 1, 0xFF, 0};
    COMM_ASSERT_TRUE(FileSystem::WriteAllBytes(file, payload.data(), payload.size(), false, &error));
    std::vector<uint8> data;
    COMM_ASSERT_TRUE(FileSystem::ReadAllBytes(file, data, &error));
    COMM_EXPECT_EQ(data, payload);
    COMM_EXPECT_FALSE(FileSystem::CreateDirs(file, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotDirectory);

    std::FILE* stream = FileSystem::FopenUtf8(file, "rb", &error);
    COMM_ASSERT_TRUE(stream != nullptr);
    COMM_EXPECT_EQ(std::fgetc(stream), 0);
    COMM_EXPECT_EQ(std::fclose(stream), 0);

    std::vector<uint8> replacement(140000, 0x83);
    replacement.back() = 0;
    COMM_ASSERT_TRUE(FileSystem::WriteAllBytes(file, replacement.data(), replacement.size(), true,
                                              &error));
    COMM_ASSERT_TRUE(FileSystem::ReadAllBytes(file, data, &error));
    COMM_EXPECT_EQ(data, replacement);
    COMM_ASSERT_TRUE(FileSystem::WriteAllBytes(empty, nullptr, 0, true, &error));
    COMM_ASSERT_TRUE(FileSystem::ReadAllBytes(empty, data, &error));
    COMM_EXPECT_TRUE(data.empty());

    const std::string text = u8"内容\n";
    COMM_ASSERT_TRUE(FileSystem::WriteAllText(file, text, true, &error));
    FileStat stat = {};
    uint64 size = 0;
    COMM_ASSERT_TRUE(FileSystem::Stat(file, stat, &error));
    COMM_EXPECT_EQ(stat.type, FileType::kRegular);
    COMM_EXPECT_TRUE(stat.readable);
    COMM_EXPECT_TRUE(stat.writable);
    COMM_EXPECT_TRUE(stat.mtime_sec > 0);
    COMM_EXPECT_TRUE(stat.ctime_sec > 0);
    COMM_ASSERT_TRUE(FileSystem::FileSize(file, size, &error));
    COMM_EXPECT_EQ(size, static_cast<uint64>(text.size()));
    COMM_EXPECT_EQ(stat.size_bytes, size);
    COMM_EXPECT_TRUE(FileSystem::Exists(file));
    COMM_EXPECT_TRUE(FileSystem::IsFile(file));
    COMM_EXPECT_FALSE(FileSystem::IsDir(file));

    COMM_ASSERT_TRUE(FileSystem::WriteAllText(copy, "old"));
    COMM_EXPECT_FALSE(FileSystem::Copy(file, copy, false, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kAlreadyExists);
    std::string copied;
    COMM_ASSERT_TRUE(FileSystem::ReadAllText(copy, copied));
    COMM_EXPECT_EQ(copied, "old");
    COMM_ASSERT_TRUE(FileSystem::Copy(file, copy, true, &error));
    COMM_ASSERT_TRUE(FileSystem::ReadAllText(copy, copied));
    COMM_EXPECT_EQ(copied, text);
    COMM_EXPECT_FALSE(FileSystem::Copy(file, file, true, &error));
    COMM_ASSERT_TRUE(FileSystem::ReadAllText(file, copied));
    COMM_EXPECT_EQ(copied, text);

    COMM_ASSERT_TRUE(FileSystem::WriteAllText(copy, "renamed"));
    COMM_ASSERT_TRUE(FileSystem::Rename(copy, file, &error));
    COMM_ASSERT_TRUE(FileSystem::ReadAllText(file, copied));
    COMM_EXPECT_EQ(copied, "renamed");
    COMM_EXPECT_FALSE(FileSystem::Exists(copy, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);

    // Replacement of an existing directory fails without leaving a sibling temporary.
    COMM_EXPECT_FALSE(FileSystem::WriteAllText(nested, "must not replace directory", true, &error));
    COMM_EXPECT_NE(error, ErrorCode::kOk);
    COMM_EXPECT_TRUE(FileSystem::IsDir(nested));
    std::vector<DirEntry> entries;
    COMM_ASSERT_TRUE(FileSystem::ListDir(Path::DirName(nested), entries, &error));
    COMM_EXPECT_EQ(entries.size(), size_t(1));
    COMM_ASSERT_TRUE(FileSystem::ListDir(dir, entries, &error));
    COMM_EXPECT_EQ(entries.size(), size_t(3));
    bool found_file = false;
    for (const DirEntry& entry : entries)
    {
        COMM_EXPECT_NE(entry.name, ".");
        COMM_EXPECT_NE(entry.name, "..");
        if (entry.name == u8"文件_中文.txt")
        {
            found_file = true;
            COMM_EXPECT_EQ(entry.full_path, file);
            COMM_EXPECT_EQ(entry.type, FileType::kRegular);
        }
    }
    COMM_EXPECT_TRUE(found_file);
    COMM_EXPECT_TRUE(FileSystem::Remove(empty, &error));
    COMM_EXPECT_FALSE(FileSystem::Remove(empty, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_TRUE(FileSystem::Remove(nested, &error));
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(dir, &error));
    COMM_EXPECT_FALSE(FileSystem::Exists(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
}

COMM_TEST(fs_location_and_errors)
{
    std::string path;
    std::string dir;
    ErrorCode error = ErrorCode::kError;
    COMM_ASSERT_TRUE(FileSystem::CurrentDir(path, &error));
    COMM_EXPECT_TRUE(FileSystem::IsDir(path));
    COMM_ASSERT_TRUE(FileSystem::TempDir(path, &error));
    COMM_ASSERT_TRUE(!path.empty());
    // TMPDIR may be a symlink; resolve it as an ancestor to check the directory.
    const char slash = Path::NativeSeparator();
    COMM_EXPECT_TRUE(FileSystem::IsDir((path.back() == slash ? path : path + slash) + "."));
    COMM_ASSERT_TRUE(FileSystem::ExecutablePath(path, &error));
    COMM_EXPECT_TRUE(Path::IsAbsolute(path));
    COMM_EXPECT_TRUE(FileSystem::IsFile(path));
    COMM_ASSERT_TRUE(FileSystem::ExecutableDir(dir, &error));
    COMM_EXPECT_EQ(dir, Path::DirName(path));
    COMM_EXPECT_TRUE(FileSystem::IsDir(dir));

    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    const std::string missing = Path::Join(temp.path, "missing");
    COMM_EXPECT_EQ(FileSystem::FopenUtf8(missing, "rb", &error), nullptr);
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_EQ(FileSystem::FopenUtf8("", "rb", &error), nullptr);
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(FileSystem::WriteAllBytes(missing, nullptr, 1, true, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(FileSystem::RemoveAll("", &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(FileSystem::RemoveAll("/", &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(FileSystem::RemoveAll(Path::Join(temp.path, ".."), &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
}

COMM_TEST(fs_remove_all_empty_and_nested_utf8_directories)
{
    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    const std::string empty = Path::Join(temp.path, u8"空目录");
    ErrorCode error = ErrorCode::kError;
    COMM_ASSERT_TRUE(FileSystem::CreateDir(empty));
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(empty, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_FALSE(FileSystem::Exists(empty, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);

    const std::string tree = Path::Join(temp.path, u8"目录");
    const std::string nested = Path::Join(tree, u8"子目录");
    COMM_ASSERT_TRUE(FileSystem::CreateDirs(nested));
    // On Windows, these entries fill more than one directory enumeration buffer.
    const std::string prefix(60, 'a');
    for (int i = 0; i < 128; ++i)
    {
        COMM_ASSERT_TRUE(FileSystem::WriteAllText(Path::Join(nested, prefix + std::to_string(i)), ""));
    }
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(tree, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_FALSE(FileSystem::Exists(tree, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
}

#if defined(COMM_OS_WINDOWS)
COMM_TEST(fs_remove_all_file_does_not_require_read_sharing)
{
    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    const std::string file = Path::Join(temp.path, "file");
    COMM_ASSERT_TRUE(FileSystem::WriteAllText(file, "data"));
    std::wstring wide;
    COMM_ASSERT_TRUE(comm::win_detail::Utf8ToWide(file, wide));

    // Permit a new DELETE handle, but no additional data reader.
    const HANDLE reader = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    COMM_ASSERT_TRUE(reader != INVALID_HANDLE_VALUE);
    ErrorCode error = ErrorCode::kError;
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(file, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_TRUE(CloseHandle(reader) != FALSE);
    COMM_EXPECT_FALSE(FileSystem::Exists(file, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
}

COMM_TEST(fs_remove_all_directory_rejects_existing_delete_access)
{
    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    const std::string dir = Path::Join(temp.path, "directory");
    COMM_ASSERT_TRUE(FileSystem::CreateDir(dir));
    std::wstring wide;
    COMM_ASSERT_TRUE(comm::win_detail::Utf8ToWide(dir, wide));

    // A handle with DELETE could rename the directory during traversal.
    const HANDLE handle = CreateFileW(wide.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    COMM_ASSERT_TRUE(handle != INVALID_HANDLE_VALUE);
    ErrorCode error = ErrorCode::kError;
    COMM_EXPECT_FALSE(FileSystem::RemoveAll(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kBusy);
    COMM_EXPECT_TRUE(CloseHandle(handle) != FALSE);
    COMM_EXPECT_TRUE(FileSystem::IsDir(dir));
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(dir, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
}
#endif

#if defined(COMM_OS_POSIX)
COMM_TEST(fs_remove_all_never_traverses_symlinks)
{
    TempTree temp;
    COMM_ASSERT_TRUE(!temp.path.empty());
    const std::string outside = Path::Join(temp.path, "outside");
    const std::string tree = Path::Join(temp.path, "tree");
    const std::string sentinel = Path::Join(outside, "keep\\this");
    const std::string child_link = Path::Join(tree, "link");
    const std::string top_link = Path::Join(temp.path, "link");
    const std::string dangling = Path::Join(tree, "dangling");
    COMM_ASSERT_TRUE(FileSystem::CreateDir(outside));
    COMM_ASSERT_TRUE(FileSystem::CreateDir(tree));
    COMM_ASSERT_TRUE(FileSystem::WriteAllText(sentinel, "untouched", true));
    COMM_ASSERT_TRUE(symlink(outside.c_str(), child_link.c_str()) == 0);
    COMM_ASSERT_TRUE(symlink(outside.c_str(), top_link.c_str()) == 0);
    COMM_ASSERT_TRUE(symlink("nonexistent", dangling.c_str()) == 0);
    FileStat info = {};
    COMM_ASSERT_TRUE(FileSystem::Stat(child_link, info));
    COMM_EXPECT_EQ(info.type, FileType::kSymlink);
    std::vector<DirEntry> entries;
    COMM_ASSERT_TRUE(FileSystem::ListDir(tree, entries));
    COMM_EXPECT_EQ(entries.size(), size_t(2));
    for (const DirEntry& entry : entries)
    {
        COMM_EXPECT_EQ(entry.type, FileType::kSymlink);
    }
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(top_link + "///"));
    COMM_EXPECT_FALSE(FileSystem::Exists(top_link));
    COMM_EXPECT_TRUE(FileSystem::RemoveAll(tree));
    COMM_EXPECT_FALSE(FileSystem::Exists(tree));
    std::string text;
    COMM_ASSERT_TRUE(FileSystem::ReadAllText(sentinel, text));
    COMM_EXPECT_EQ(text, "untouched");
}
#endif

int main()
{
    return COMM_RUN_ALL_TESTS();
}
