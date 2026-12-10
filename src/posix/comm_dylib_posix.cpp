#include "comm_dylib.h"

#include <dlfcn.h>

namespace comm
{
bool DynamicLibrary::Open(const std::string& utf8_path, ErrorCode* out_err)
{
    Close();
    if (utf8_path.empty() || utf8_path.find('\0') != std::string::npos)
    {
        return Fail(ErrorCode::kInvalidArg, nullptr, out_err);
    }

    handle_ = dlopen(utf8_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle_ == nullptr)
    {
        return Fail(ErrorCode::kError, dlerror(), out_err);
    }
    SetError(out_err, ErrorCode::kOk);
    return true;
}

void DynamicLibrary::Close()
{
    if (handle_ != nullptr)
    {
        if (dlclose(handle_) != 0)
        {
            Fail(ErrorCode::kError, dlerror(), nullptr);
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

    dlerror();
    void* symbol = dlsym(handle_, name.c_str());
    const char* error = dlerror();
    if (error != nullptr)
    {
        Fail(ErrorCode::kNotFound, error, out_err);
        return nullptr;
    }
    SetError(out_err, ErrorCode::kOk);
    return symbol;
}

const char* DynamicLibrary::DefaultSuffix()
{
#if defined(COMM_OS_APPLE)
    return ".dylib";
#else
    return ".so";
#endif
}
}
