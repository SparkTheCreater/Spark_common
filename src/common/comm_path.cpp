#include "comm_fs.h"

#include <vector>

namespace comm
{
namespace
{
struct Root
{
    size_t end;
    bool absolute;
    std::string prefix;
    char separator;
};

bool HasDrive(const std::string& path)
{
    return path.size() >= 2 && path[1] == ':' &&
           ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'));
}

bool StartsUnc(const std::string& path)
{
#if defined(COMM_OS_WINDOWS)
    return path.size() >= 2 && Path::IsSeparator(path[0]) && Path::IsSeparator(path[1]);
#else
    return path.size() >= 2 && path[0] == '\\' && path[1] == '\\';
#endif
}

size_t SkipSeparators(const std::string& path, size_t i)
{
    while (i < path.size() && Path::IsSeparator(path[i]))
    {
        ++i;
    }
    return i;
}

size_t ComponentEnd(const std::string& path, size_t i)
{
    while (i < path.size() && !Path::IsSeparator(path[i]))
    {
        ++i;
    }
    return i;
}

Root ParseRoot(const std::string& path)
{
    Root root = {0, false, std::string(), Path::NativeSeparator()};
    if (HasDrive(path))
    {
        root.end = 2;
        root.prefix = path.substr(0, 2);
        if (path.size() > 2 && Path::IsSeparator(path[2]))
        {
            root.absolute = true;
            root.separator = path[2];
            root.prefix += root.separator;
            root.end = SkipSeparators(path, 2);
        }
    }
    else if (!path.empty() && Path::IsSeparator(path[0]))
    {
        root.absolute = true;
        root.separator = path[0];
        root.prefix += root.separator;
        root.end = SkipSeparators(path, 0);
        if (StartsUnc(path) && root.end == 2)
        {
            const size_t server_end = ComponentEnd(path, 2);
            const size_t share_start = SkipSeparators(path, server_end);
            const size_t share_end = ComponentEnd(path, share_start);
            const std::string server = path.substr(2, server_end - 2);
            const std::string share = path.substr(share_start, share_end - share_start);
            if (!server.empty() && server != "." && server != ".." &&
                !share.empty() && share != "." && share != "..")
            {
                root.prefix += root.separator + server + root.separator + share;
                root.end = SkipSeparators(path, share_end);
            }
        }
    }
    return root;
}

size_t TrimSeparators(const std::string& path, size_t end, size_t floor)
{
    while (end > floor && Path::IsSeparator(path[end - 1]))
    {
        --end;
    }
    return end;
}

size_t BaseStart(const std::string& path, size_t end, size_t floor)
{
    while (end > floor && !Path::IsSeparator(path[end - 1]))
    {
        --end;
    }
    return end;
}
}

char Path::NativeSeparator()
{
#if defined(COMM_OS_WINDOWS)
    return '\\';
#else
    return '/';
#endif
}

bool Path::IsSeparator(char ch)
{
    return ch == '/' || ch == '\\';
}

bool Path::IsAbsolute(const std::string& path)
{
#if defined(COMM_OS_WINDOWS)
    return (HasDrive(path) && path.size() > 2 && IsSeparator(path[2])) || StartsUnc(path);
#else
    return !path.empty() && path[0] == '/';
#endif
}

std::string Path::Join(const std::string& lhs, const std::string& rhs)
{
    if (lhs.empty() || IsAbsolute(rhs))
    {
        return rhs;
    }
    if (rhs.empty())
    {
        return lhs;
    }
    const Root root = ParseRoot(lhs);
    const size_t end = TrimSeparators(lhs, lhs.size(), root.end);
    std::string result = end > root.end ? lhs.substr(0, end) : root.prefix;
    const size_t start = SkipSeparators(rhs, 0);
    if (start == rhs.size())
    {
        return result;
    }
    if (!IsSeparator(result.back()) && !(end == root.end && !root.absolute))
    {
        result += root.separator;
    }
    result.append(rhs, start, std::string::npos);
    return result;
}

std::string Path::Normalize(const std::string& path)
{
    if (path.empty())
    {
        return path;
    }
    const Root root = ParseRoot(path);
    std::vector<std::string> components;
    for (size_t start = root.end; start < path.size();)
    {
        const size_t end = ComponentEnd(path, start);
        const std::string part = path.substr(start, end - start);
        if (part == ".." && !components.empty() && components.back() != "..")
        {
            components.pop_back();
        }
        else if (part != "." && (part != ".." || !root.absolute))
        {
            components.push_back(part);
        }
        start = SkipSeparators(path, end);
    }

    std::string result = root.prefix;
    for (const std::string& part : components)
    {
        if (!result.empty() && !IsSeparator(result.back()) &&
            (root.absolute || result.size() != root.prefix.size()))
        {
            result += root.separator;
        }
        result += part;
    }
    return result.empty() ? "." : result;
}

std::string Path::DirName(const std::string& path)
{
    const Root root = ParseRoot(path);
    const size_t end = TrimSeparators(path, path.size(), root.end);
    const size_t base = BaseStart(path, end, root.end);
    const size_t dir_end = TrimSeparators(path, base, root.end);
    if (dir_end > root.end)
    {
        return path.substr(0, dir_end);
    }
    return root.prefix.empty() ? "." : root.prefix;
}

std::string Path::BaseName(const std::string& path)
{
    const Root root = ParseRoot(path);
    const size_t end = TrimSeparators(path, path.size(), root.end);
    if (end == root.end)
    {
        return root.prefix;
    }
    const size_t base = BaseStart(path, end, root.end);
    return path.substr(base, end - base);
}

std::string Path::Extension(const std::string& path)
{
    const Root root = ParseRoot(path);
    const size_t end = TrimSeparators(path, path.size(), root.end);
    const size_t base = BaseStart(path, end, root.end);
    const std::string name = path.substr(base, end - base);
    const size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 || name == ".." ? "" : name.substr(dot);
}
}
