#ifndef COMM_FS_H
#define COMM_FS_H

#include "comm_platform.h"

#include <string>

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
}

#endif
