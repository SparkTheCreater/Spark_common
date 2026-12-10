#include "comm_dylib.h"
#include "win/win_utf8.h"

namespace comm
{
namespace
{
std::string DescribeError(DWORD error)
{
    wchar_t buffer[512];
    std::string message;
    if (FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, error, 0, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(*buffer)),
                       nullptr) != 0 && win_detail::WideToUtf8(buffer, message))
    {
        return message;
    }
    return "Windows error " + std::to_string(error);
}
}

bool DynamicLibrary::Open(const std::string& utf8_path, ErrorCode* out_err)
{
    Close();
    if (utf8_path.empty() || utf8_path.find('\0') != std::string::npos)
    {
        return Fail(ErrorCode::kInvalidArg, nullptr, out_err);
    }

    std::wstring path;
    ErrorCode error;
    if (!win_detail::Utf8ToWide(utf8_path, path, &error))
    {
        return Fail(error, nullptr, out_err);
    }

    handle_ = LoadLibraryW(path.c_str());
    if (handle_ == nullptr)
    {
        const DWORD native = GetLastError();
        error = native == ERROR_MOD_NOT_FOUND ? ErrorCode::kNotFound
                                              : MapSystemError(static_cast<int32>(native));
        return Fail(error, DescribeError(native).c_str(), out_err);
    }
    SetError(out_err, ErrorCode::kOk);
    return true;
}

void DynamicLibrary::Close()
{
    if (handle_ != nullptr)
    {
        if (!FreeLibrary(static_cast<HMODULE>(handle_)))
        {
            const DWORD native = GetLastError();
            Fail(MapSystemError(static_cast<int32>(native)), DescribeError(native).c_str(), nullptr);
        }
        handle_ = nullptr;
    }
}

void* DynamicLibrary::GetSymbol(const std::string& name, ErrorCode* out_err) const
{
    if (!IsOpen() || name.empty() || name.find('\0') != std::string::npos)
    {
        Fail(ErrorCode::kInvalidArg, nullptr, out_err);
        return nullptr;
    }

    const FARPROC symbol = GetProcAddress(static_cast<HMODULE>(handle_), name.c_str());
    if (symbol == nullptr)
    {
        const DWORD native = GetLastError();
        Fail(ErrorCode::kNotFound, DescribeError(native).c_str(), out_err);
        return nullptr;
    }
    void* address = nullptr;
    static_assert(sizeof(address) == sizeof(symbol), "Symbol pointer sizes must match");
    std::memcpy(&address, &symbol, sizeof(address));
    SetError(out_err, ErrorCode::kOk);
    return address;
}

const char* DynamicLibrary::DefaultSuffix()
{
    return ".dll";
}
}
