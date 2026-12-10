#ifndef COMM_WIN_UTF8_H
#define COMM_WIN_UTF8_H

#include "comm_platform.h"

#if defined(COMM_OS_WINDOWS)

#include "comm_error.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <climits>
#include <string>

namespace comm
{
namespace win_detail
{
namespace utf8_detail
{
inline int Convert(const char* input, int length, wchar_t* output, int capacity)
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input, length, output, capacity);
}

inline int Convert(const wchar_t* input, int length, char* output, int capacity)
{
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input, length,
                              output, capacity, nullptr, nullptr);
}

template <typename Char, typename OutChar>
bool ConvertString(const Char* input, size_t length, std::basic_string<OutChar>& output,
                   ErrorCode* out_err)
{
    if (length == 0)
    {
        output.clear();
        SetError(out_err, ErrorCode::kOk);
        return true;
    }
    if (length > static_cast<size_t>(INT_MAX))
    {
        SetError(out_err, ErrorCode::kOverflow);
        return false;
    }

    const int input_length = static_cast<int>(length);
    const int required = Convert(input, input_length, static_cast<OutChar*>(nullptr), 0);
    if (required == 0)
    {
        SetError(out_err, LastSystemError());
        return false;
    }
    const size_t output_length = static_cast<size_t>(required);
    if (output_length > output.max_size())
    {
        SetError(out_err, ErrorCode::kOverflow);
        return false;
    }

    std::basic_string<OutChar> converted(output_length, OutChar());
    if (Convert(input, input_length, &converted[0], required) == 0)
    {
        SetError(out_err, LastSystemError());
        return false;
    }
    output.swap(converted);
    SetError(out_err, ErrorCode::kOk);
    return true;
}

template <typename Char, typename OutChar>
bool ConvertCString(const Char* input, std::basic_string<OutChar>& output, ErrorCode* out_err)
{
    if (input == nullptr)
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return false;
    }
    return ConvertString(input, std::char_traits<Char>::length(input), output, out_err);
}
}

inline bool Utf8ToWide(const char* utf8, std::wstring& out_wide, ErrorCode* out_err = nullptr)
{
    return utf8_detail::ConvertCString(utf8, out_wide, out_err);
}

inline bool Utf8ToWide(const std::string& utf8, std::wstring& out_wide, ErrorCode* out_err = nullptr)
{
    return utf8_detail::ConvertString(utf8.data(), utf8.size(), out_wide, out_err);
}

inline bool WideToUtf8(const wchar_t* wide, std::string& out_utf8, ErrorCode* out_err = nullptr)
{
    return utf8_detail::ConvertCString(wide, out_utf8, out_err);
}

inline bool WideToUtf8(const std::wstring& wide, std::string& out_utf8, ErrorCode* out_err = nullptr)
{
    return utf8_detail::ConvertString(wide.data(), wide.size(), out_utf8, out_err);
}
}
}

#endif
#endif
