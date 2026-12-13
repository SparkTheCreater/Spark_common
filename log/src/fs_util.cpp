#include "internal/fs_util.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace comm_log
{

static bool IsDirectory(const std::string& path)
{
#if defined(_WIN32)
    DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool MkdirOne(const std::string& dir, int mode)
{
    if (dir.empty())
    {
        return false;
    }
    if (IsDirectory(dir))
    {
        return true;
    }
#if defined(_WIN32)
    (void)mode;
    if (CreateDirectoryA(dir.c_str(), NULL) != 0)
    {
        return true;
    }
    return GetLastError() == ERROR_ALREADY_EXISTS && IsDirectory(dir);
#else
    if (mkdir(dir.c_str(), (mode_t)mode) == 0)
    {
        return true;
    }
    return errno == EEXIST && IsDirectory(dir);
#endif
}

bool FsUtil::EnsureDir(const std::string& dir, int mode)
{
    if (dir.empty())
    {
        return false;
    }
    std::string path;
    path.reserve(dir.size() + 1);

    for (size_t i = 0; i < dir.size(); ++i)
    {
        char c = dir[i];
        path.push_back(c);
#if defined(_WIN32)
        if ((c == '/' || c == '\\') && path.size() > 1)
        {
            if (path.size() == 3 && path[1] == ':')
            {
                continue;
            }
            if (!MkdirOne(path, mode))
            {
                return false;
            }
        }
#else
        if (c == '/' && path.size() > 1)
        {
            if (!MkdirOne(path, mode))
            {
                return false;
            }
        }
#endif
    }
    if (!MkdirOne(path, mode))
    {
        return false;
    }
    return true;
}

bool FsUtil::ListFiles(const std::string& dir, std::vector<std::string>& names)
{
    names.clear();
#if defined(_WIN32)
    std::string pattern = dir;
    if (!pattern.empty() && pattern[pattern.size() - 1] != '/' && pattern[pattern.size() - 1] != '\\')
    {
        pattern.push_back('\\');
    }
    pattern.push_back('*');

    WIN32_FIND_DATAA fd;
    HANDLE handle = FindFirstFileA(pattern.c_str(), &fd);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    do
    {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0)
        {
            continue;
        }
        names.push_back(fd.cFileName);
    }
    while (FindNextFileA(handle, &fd) != 0);
    FindClose(handle);
    return true;
#else
    DIR* dp = opendir(dir.c_str());
    if (!dp)
    {
        return false;
    }

    struct dirent* ent = NULL;
    while ((ent = readdir(dp)) != NULL)
    {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
        {
            continue;
        }
        names.push_back(ent->d_name);
    }
    closedir(dp);
    return true;
#endif
}

bool FsUtil::RemoveFile(const std::string& path)
{
#if defined(_WIN32)
    return DeleteFileA(path.c_str()) != 0;
#else
    return (unlink(path.c_str()) == 0);
#endif
}

bool FsUtil::StatFile(const std::string& path, FileStat& st)
{
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data) == 0)
    {
        return false;
    }
    ULARGE_INTEGER sz;
    sz.LowPart = data.nFileSizeLow;
    sz.HighPart = data.nFileSizeHigh;
    st.size = static_cast<uint64>(sz.QuadPart);
    return true;
#else
    struct stat sb;
    if (stat(path.c_str(), &sb) != 0)
    {
        return false;
    }
    st.size = (uint64)sb.st_size;
    return true;
#endif
}

}
