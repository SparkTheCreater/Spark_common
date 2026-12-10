#include "win/win_utf8.h"

#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#if defined(COMM_OS_WINDOWS)
#include <fcntl.h>
#include <io.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace
{
bool Write(FILE* stream, const std::string& data)
{
    return std::fwrite(data.data(), 1, data.size(), stream) == data.size() && std::fflush(stream) == 0;
}

bool WriteEnvironment(const std::string& key)
{
#if defined(COMM_OS_WINDOWS)
    std::wstring name;
    if (!comm::win_detail::Utf8ToWide(key, name))
    {
        return false;
    }
    const DWORD size = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
    if (size == 0)
    {
        return GetLastError() == ERROR_ENVVAR_NOT_FOUND || GetLastError() == ERROR_SUCCESS;
    }
    std::wstring value(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(name.c_str(), &value[0], size);
    if (length >= size)
    {
        return false;
    }
    value.resize(length);
    std::string utf8;
    return comm::win_detail::WideToUtf8(value, utf8) && Write(stdout, utf8);
#else
    const char* value = std::getenv(key.c_str());
    return value == nullptr || Write(stdout, value);
#endif
}

bool WriteWorkingDir()
{
#if defined(COMM_OS_WINDOWS)
    const DWORD size = GetCurrentDirectoryW(0, nullptr);
    if (size == 0)
    {
        return false;
    }
    std::wstring path(size, L'\0');
    const DWORD length = GetCurrentDirectoryW(size, &path[0]);
    if (length == 0 || length >= size)
    {
        return false;
    }
    path.resize(length);
    std::string utf8;
    return comm::win_detail::WideToUtf8(path, utf8) && Write(stdout, utf8);
#else
    std::vector<char> path(256);
    while (getcwd(path.data(), path.size()) == nullptr)
    {
        if (errno != ERANGE)
        {
            return false;
        }
        path.resize(path.size() * 2);
    }
    return Write(stdout, path.data());
#endif
}

bool FloodBoth(long kb)
{
    const std::string out(1024, 'o');
    const std::string err(1024, 'e');
    // Alternate chunks so either undrained stream can stall the other.
    for (long i = 0; i < kb; ++i)
    {
        if (!Write(stdout, out) || !Write(stderr, err))
        {
            return false;
        }
    }
    return true;
}
}

#if defined(COMM_OS_WINDOWS)
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
#if defined(COMM_OS_WINDOWS)
    if (_setmode(_fileno(stdout), _O_BINARY) < 0 || _setmode(_fileno(stderr), _O_BINARY) < 0)
    {
        return 2;
    }
#endif
    std::vector<std::string> args(static_cast<size_t>(argc));
    for (int i = 1; i < argc; ++i)
    {
#if defined(COMM_OS_WINDOWS)
        if (!comm::win_detail::WideToUtf8(argv[i], args[static_cast<size_t>(i)]))
        {
            return 2;
        }
#else
        args[static_cast<size_t>(i)] = argv[i];
#endif
    }

    int exit_code = 0;
    for (size_t i = 1; i < args.size(); ++i)
    {
        const std::string& flag = args[i];
        if (flag == "--dump-args")
        {
            while (++i < args.size())
            {
                if (!Write(stdout, args[i] + '\n'))
                {
                    return 2;
                }
            }
            break;
        }
        if (flag == "--cwd")
        {
            if (!WriteWorkingDir())
            {
                return 2;
            }
            continue;
        }
        if (++i == args.size())
        {
            return 2;
        }
        const std::string& value = args[i];
        if (flag == "--stdout" || flag == "--stderr")
        {
            if (!Write(flag == "--stdout" ? stdout : stderr, value))
            {
                return 2;
            }
        }
        else if (flag == "--env")
        {
            if (!WriteEnvironment(value))
            {
                return 2;
            }
        }
        else
        {
            char* end = nullptr;
            const long number = std::strtol(value.c_str(), &end, 10);
            if (value.empty() || *end != '\0' || number < 0 || number >= LONG_MAX)
            {
                return 2;
            }
            if (flag == "--exit" && number <= 255)
            {
                exit_code = static_cast<int>(number);
            }
            else if (flag == "--sleep-ms")
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(number));
            }
            else if (flag != "--flood-both" || !FloodBoth(number))
            {
                return 2;
            }
        }
    }
    return exit_code;
}
