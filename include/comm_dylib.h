#ifndef COMM_DYLIB_H
#define COMM_DYLIB_H

#include "comm_error.h"

#include <cstring>
#include <string>

namespace comm
{
class DynamicLibrary
{
public:
    DynamicLibrary();
    ~DynamicLibrary();
    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;
    DynamicLibrary(DynamicLibrary&& other) noexcept;
    DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;

    bool Open(const std::string& utf8_path, ErrorCode* out_err = nullptr);
    void Close();
    bool IsOpen() const;

    // A null symbol address can be valid; check out_err to distinguish it.
    // Symbol addresses remain valid only while the library is loaded.
    void* GetSymbol(const std::string& name, ErrorCode* out_err = nullptr) const;

    template <typename Fn>
    Fn GetSymbolAs(const std::string& name, ErrorCode* out_err = nullptr) const
    {
        static_assert(sizeof(Fn) == sizeof(void*), "Symbol pointer sizes must match");
        void* sym = GetSymbol(name, out_err);
        Fn fn = nullptr;
        if (sym != nullptr)
        {
            std::memcpy(&fn, &sym, sizeof(fn));
        }
        return fn;
    }

    // Successful operations do not erase the last failure.
    const std::string& LastError() const;
    static const char* DefaultSuffix();

private:
    bool Fail(ErrorCode code, const char* message, ErrorCode* out_err) const;

    void* handle_;
    mutable std::string last_error_;
};

inline DynamicLibrary::DynamicLibrary() : handle_(nullptr)
{
}

inline DynamicLibrary::~DynamicLibrary()
{
    Close();
}

inline DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept : handle_(other.handle_)
{
    last_error_.swap(other.last_error_);
    other.handle_ = nullptr;
}

inline DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept
{
    if (this != &other)
    {
        Close();
        handle_ = other.handle_;
        other.handle_ = nullptr;
        last_error_.clear();
        last_error_.swap(other.last_error_);
    }
    return *this;
}

inline bool DynamicLibrary::IsOpen() const
{
    return handle_ != nullptr;
}

inline const std::string& DynamicLibrary::LastError() const
{
    return last_error_;
}

inline bool DynamicLibrary::Fail(ErrorCode code, const char* message, ErrorCode* out_err) const
{
    last_error_ = message != nullptr ? message : ErrorToString(code);
    SetError(out_err, code);
    return false;
}
}

#endif
