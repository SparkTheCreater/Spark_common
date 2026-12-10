#ifndef COMM_DETAIL_THREAD_WIN_H
#define COMM_DETAIL_THREAD_WIN_H

#include <windows.h>
#include <process.h>
#include <cstring>

typedef HANDLE COMM_THREAD_HANDLE;
#define COMM_INVALID_THREAD ((COMM_THREAD_HANDLE)(NULL))

namespace comm
{
namespace detail
{

inline bool ValidThreadHandle(COMM_THREAD_HANDLE handle)
{
    return handle != COMM_INVALID_THREAD && handle != INVALID_HANDLE_VALUE;
}

inline int32 SetNativeThreadPriority(COMM_THREAD_HANDLE handle, int32 priority)
{
    // GetCurrentThread's pseudo-handle is accepted by SetThreadPriority.
    return handle != COMM_INVALID_THREAD && ::SetThreadPriority(handle, priority) ? RET_OK : RET_ERROR;
}

struct ThreadStartContext
{
    COMM_THREAD_START_ROUTINE start;
    void* params;
};

inline unsigned __stdcall ThreadTrampoline(void* data)
{
    ThreadStartContext* context = static_cast<ThreadStartContext*>(data);
    const COMM_THREAD_START_ROUTINE start = context->start;
    void* const params = context->params;
    delete context;
    start(params);
    return 0;
}

inline COMM_THREAD_HANDLE CreateThreadHandle(COMM_THREAD_START_ROUTINE start, void* params, uint32 stack_size,
                                             bool suspend, int32 priority, int32 policy)
{
    COMM_UNUSED(policy);
    if (start == nullptr)
    {
        return COMM_INVALID_THREAD;
    }
    ThreadStartContext* context = new (std::nothrow) ThreadStartContext{start, params};
    if (context == nullptr)
    {
        return COMM_INVALID_THREAD;
    }
    const auto raw = _beginthreadex(nullptr, stack_size, &ThreadTrampoline, context,
                                     suspend ? CREATE_SUSPENDED : 0U, nullptr);
    if (raw == 0)
    {
        delete context;
        return COMM_INVALID_THREAD;
    }
    const auto handle = reinterpret_cast<COMM_THREAD_HANDLE>(raw);
    if (priority != 0)
    {
        SetNativeThreadPriority(handle, priority);
    }
    return handle;
}

inline bool CreateDetachedThread(COMM_THREAD_START_ROUTINE start, void* params, uint32 stack_size)
{
    const auto handle = CreateThreadHandle(start, params, stack_size, false, 0, 0);
    if (handle == COMM_INVALID_THREAD)
    {
        return false;
    }
    // The thread is running and owns its arguments once Create succeeds.
    ::CloseHandle(handle);
    return true;
}

inline int32 JoinThread(COMM_THREAD_HANDLE handle)
{
    if (!ValidThreadHandle(handle) || ::GetThreadId(handle) == ::GetCurrentThreadId() ||
        ::WaitForSingleObject(handle, INFINITE) != WAIT_OBJECT_0)
    {
        return RET_ERROR;
    }
    return ::CloseHandle(handle) ? RET_OK : RET_ERROR;
}

inline int32 SuspendThreadHandle(COMM_THREAD_HANDLE handle)
{
    return ValidThreadHandle(handle) && ::SuspendThread(handle) != static_cast<DWORD>(-1) ? RET_OK : RET_ERROR;
}

inline int32 ResumeThreadHandle(COMM_THREAD_HANDLE handle)
{
    return ValidThreadHandle(handle) && ::ResumeThread(handle) != static_cast<DWORD>(-1) ? RET_OK : RET_ERROR;
}

inline int32 SetPortableThreadPriority(COMM_THREAD_HANDLE handle, ThreadPriority priority)
{
    switch (priority)
    {
        case ThreadPriority::kLowest:
            return SetNativeThreadPriority(handle, THREAD_PRIORITY_LOWEST);
        case ThreadPriority::kBelowNormal:
            return SetNativeThreadPriority(handle, THREAD_PRIORITY_BELOW_NORMAL);
        case ThreadPriority::kNormal:
            return SetNativeThreadPriority(handle, THREAD_PRIORITY_NORMAL);
        case ThreadPriority::kAboveNormal:
            return SetNativeThreadPriority(handle, THREAD_PRIORITY_ABOVE_NORMAL);
        case ThreadPriority::kHighest:
            return SetNativeThreadPriority(handle, THREAD_PRIORITY_HIGHEST);
    }
    return RET_ERROR;
}

inline int32 SetThreadScheduling(COMM_THREAD_HANDLE handle, int32 policy)
{
    COMM_UNUSED(handle);
    COMM_UNUSED(policy);
    return RET_ERROR;
}

inline void ExitThread()
{
    _endthreadex(0);
}

inline COMM_THREAD_HANDLE CurrentThreadHandle()
{
    return ::GetCurrentThread();
}

inline uint64 CurrentThreadId()
{
    return ::GetCurrentThreadId();
}

inline bool SetCurrentThreadName(const char* name)
{
    using SetDescription = HRESULT (WINAPI *)(HANDLE, PCWSTR);
    const HMODULE module = ::GetModuleHandleW(L"kernel32.dll");
    if (module == nullptr)
    {
        return false;
    }
    const FARPROC proc = ::GetProcAddress(module, "SetThreadDescription");
    if (proc == nullptr)
    {
        return false;
    }
    // Windows function pointers have the same representation; avoid MSVC's FARPROC cast warning.
    static_assert(sizeof(SetDescription) == sizeof(FARPROC), "Unexpected Windows function pointer size");
    SetDescription set_description = nullptr;
    std::memcpy(&set_description, &proc, sizeof(set_description));
    const int size = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, nullptr, 0);
    if (size == 0)
    {
        return false;
    }
    std::unique_ptr<wchar_t[]> wide(new (std::nothrow) wchar_t[static_cast<std::size_t>(size)]);
    if (!wide || ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wide.get(), size) != size)
    {
        return false;
    }
    return SUCCEEDED(set_description(::GetCurrentThread(), wide.get()));
}

using NativeTlsKey = DWORD;

inline bool CreateTlsKey(NativeTlsKey& key, PFLS_CALLBACK_FUNCTION destroy)
{
    key = ::FlsAlloc(destroy);
    return key != FLS_OUT_OF_INDEXES;
}

inline bool SetTlsKey(NativeTlsKey key, void* value)
{
    return ::FlsSetValue(key, value) != FALSE;
}

inline void* GetTlsKey(NativeTlsKey key)
{
    return ::FlsGetValue(key);
}

inline bool DestroyTlsKey(NativeTlsKey key)
{
    return ::FlsFree(key) != FALSE;
}

inline uint32 CreateLegacyTls()
{
    return static_cast<uint32>(::TlsAlloc());
}

inline bool SetLegacyTls(uint32 key, void* value)
{
    return ::TlsSetValue(key, value) != FALSE;
}

inline void* GetLegacyTls(uint32 key)
{
    return ::TlsGetValue(key);
}

inline bool DestroyLegacyTls(uint32 key)
{
    return ::TlsFree(key) != FALSE;
}

}
}

#endif
