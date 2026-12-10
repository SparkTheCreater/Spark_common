#include "comm_env.h"
#include "win/win_utf8.h"

#include <cstring>

#include <tlhelp32.h>
#include <winternl.h>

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

bool WideName(const std::string& name, std::wstring& out_name, ErrorCode* out_err)
{
    if (name.empty() || name.find('=') != std::string::npos ||
        name.find('\0') != std::string::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    return Utf8ToWide(name, out_name, out_err);
}

bool Resize(std::wstring& buffer, DWORD needed, ErrorCode* out_err)
{
    if (needed <= buffer.size() || needed > buffer.max_size())
    {
        return Result(ErrorCode::kOverflow, out_err);
    }
    buffer.resize(needed);
    return true;
}

bool MemoryBytes(bool available, uint64& out_bytes, ErrorCode* out_err)
{
    MEMORYSTATUSEX status = {};
    status.dwLength = static_cast<DWORD>(sizeof(status));
    if (!GlobalMemoryStatusEx(&status))
    {
        return Result(LastSystemError(), out_err);
    }
    out_bytes = available ? status.ullAvailPhys : status.ullTotalPhys;
    return Result(ErrorCode::kOk, out_err);
}
}

bool Env::Get(const std::string& name, std::string& out_value, ErrorCode* out_err)
{
    std::wstring wide;
    if (!WideName(name, wide, out_err))
    {
        return false;
    }
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        ::SetLastError(ERROR_SUCCESS);
        const DWORD count = GetEnvironmentVariableW(wide.c_str(), &buffer[0],
                                                   static_cast<DWORD>(buffer.size()));
        if (count == 0)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_SUCCESS)
            {
                out_value.clear();
                return Result(ErrorCode::kOk, out_err);
            }
            return Result(error == ERROR_ENVVAR_NOT_FOUND ? ErrorCode::kNotFound
                                                          : MapSystemError(static_cast<int32>(error)),
                          out_err);
        }
        if (count < buffer.size())
        {
            buffer.resize(count);
            return WideToUtf8(buffer, out_value, out_err);
        }
        if (!Resize(buffer, count, out_err))
        {
            return false;
        }
    }
}

bool Env::Set(const std::string& name, const std::string& value, ErrorCode* out_err)
{
    if (value.find('\0') != std::string::npos)
    {
        return Result(ErrorCode::kInvalidArg, out_err);
    }
    std::wstring wide_name;
    std::wstring wide_value;
    return WideName(name, wide_name, out_err) && Utf8ToWide(value, wide_value, out_err) &&
           Result(SetEnvironmentVariableW(wide_name.c_str(), wide_value.c_str())
                  ? ErrorCode::kOk : LastSystemError(), out_err);
}

bool Env::Unset(const std::string& name, ErrorCode* out_err)
{
    std::wstring wide;
    if (!WideName(name, wide, out_err))
    {
        return false;
    }
    if (SetEnvironmentVariableW(wide.c_str(), nullptr))
    {
        return Result(ErrorCode::kOk, out_err);
    }
    const DWORD error = GetLastError();
    return Result(error == ERROR_ENVVAR_NOT_FOUND ? ErrorCode::kOk
                                                  : MapSystemError(static_cast<int32>(error)), out_err);
}

std::string Env::OsName()
{
    return "Windows";
}

std::string Env::OsVersion()
{
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const FARPROC address = ntdll != nullptr ? GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
    if (address != nullptr)
    {
        using QueryVersion = LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
        QueryVersion query = nullptr;
        // Avoid MSVC's unsafe function-pointer cast diagnostic; the ABI is known.
        static_assert(sizeof(query) == sizeof(address), "Windows function pointer size mismatch");
        std::memcpy(&query, &address, sizeof(query));
        RTL_OSVERSIONINFOW version = {};
        version.dwOSVersionInfoSize = static_cast<DWORD>(sizeof(version));
        if (query(&version) == 0)
        {
            return std::to_string(version.dwMajorVersion) + "." +
                   std::to_string(version.dwMinorVersion) + "." +
                   std::to_string(version.dwBuildNumber);
        }
    }
    return "unknown";
}

std::string Env::ArchName()
{
#if defined(COMM_ARCH_X64)
    return "x86_64";
#elif defined(COMM_ARCH_X86)
    return "x86";
#elif defined(COMM_ARCH_ARM64)
    return "arm64";
#else
    return "arm";
#endif
}

bool Env::HostName(std::string& out_name, ErrorCode* out_err)
{
    std::wstring buffer(256, L'\0');
    for (;;)
    {
        DWORD count = static_cast<DWORD>(buffer.size());
        if (GetComputerNameExW(ComputerNameDnsHostname, &buffer[0], &count))
        {
            buffer.resize(count);
            return WideToUtf8(buffer, out_name, out_err);
        }
        const DWORD error = GetLastError();
        if (error != ERROR_MORE_DATA)
        {
            return Result(MapSystemError(static_cast<int32>(error)), out_err);
        }
        if (!Resize(buffer, count, out_err))
        {
            return false;
        }
    }
}

uint64 Env::Pid()
{
    return GetCurrentProcessId();
}

uint64 Env::Ppid()
{
    const DWORD pid = GetCurrentProcessId();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    PROCESSENTRY32W entry = {};
    entry.dwSize = static_cast<DWORD>(sizeof(entry));
    DWORD parent = 0;
    if (Process32FirstW(snapshot, &entry))
    {
        do
        {
            if (entry.th32ProcessID == pid)
            {
                parent = entry.th32ParentProcessID;
                break;
            }
        }
        while (Process32NextW(snapshot, &entry));
    }
    return CloseHandle(snapshot) ? static_cast<uint64>(parent) : 0;
}

uint32 Env::ProcessorCount()
{
    const DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (count != 0)
    {
        return static_cast<uint32>(count);
    }
    SYSTEM_INFO info = {};
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors != 0 ? static_cast<uint32>(info.dwNumberOfProcessors) : 1U;
}

bool Env::TotalMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    return MemoryBytes(false, out_bytes, out_err);
}

bool Env::AvailableMemoryBytes(uint64& out_bytes, ErrorCode* out_err)
{
    return MemoryBytes(true, out_bytes, out_err);
}
}
