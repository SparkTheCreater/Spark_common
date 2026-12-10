#ifndef COMM_DETAIL_THREAD_POSIX_H
#define COMM_DETAIL_THREAD_POSIX_H

#include <pthread.h>
#include <sched.h>
#include <unistd.h>

#if !defined(COMM_OS_APPLE)
#include <sys/syscall.h>
#endif

typedef pthread_t COMM_THREAD_HANDLE;
#define COMM_INVALID_THREAD ((COMM_THREAD_HANDLE)(-1))

namespace comm
{
namespace detail
{

inline bool ValidThreadHandle(COMM_THREAD_HANDLE handle)
{
    return handle != COMM_INVALID_THREAD && handle != COMM_THREAD_HANDLE();
}

inline COMM_THREAD_HANDLE CreatePosixThread(COMM_THREAD_START_ROUTINE start, void* params, uint32 stack_size,
                                            bool detached, int32 priority, int32 policy)
{
    if (start == nullptr)
    {
        return COMM_INVALID_THREAD;
    }
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0)
    {
        return COMM_INVALID_THREAD;
    }
    COMM_THREAD_HANDLE handle = COMM_INVALID_THREAD;
    bool configured = (stack_size == 0 || pthread_attr_setstacksize(&attr, stack_size) == 0) &&
        (!detached || pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0);
    if (configured && (policy != 0 || priority != 0))
    {
        sched_param param = {};
        param.sched_priority = priority;
        configured = (policy == 0 || pthread_attr_setschedpolicy(&attr, policy) == 0) &&
            pthread_attr_setschedparam(&attr, &param) == 0 &&
            pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) == 0;
    }
    if (configured && pthread_create(&handle, &attr, start, params) != 0)
    {
        handle = COMM_INVALID_THREAD;
    }
    pthread_attr_destroy(&attr);
    return handle;
}

inline COMM_THREAD_HANDLE CreateThreadHandle(COMM_THREAD_START_ROUTINE start, void* params, uint32 stack_size,
                                             bool suspend, int32 priority, int32 policy)
{
    if (suspend)
    {
        return COMM_INVALID_THREAD;
    }
    return CreatePosixThread(start, params, stack_size, false, priority, policy);
}

inline bool CreateDetachedThread(COMM_THREAD_START_ROUTINE start, void* params, uint32 stack_size)
{
    return CreatePosixThread(start, params, stack_size, true, 0, 0) != COMM_INVALID_THREAD;
}

inline int32 JoinThread(COMM_THREAD_HANDLE handle)
{
    return ValidThreadHandle(handle) && !pthread_equal(pthread_self(), handle) &&
        pthread_join(handle, nullptr) == 0 ? RET_OK : RET_ERROR;
}

inline int32 SuspendThreadHandle(COMM_THREAD_HANDLE handle)
{
    COMM_UNUSED(handle);
    return COMM_NOSUPPORT;
}

inline int32 ResumeThreadHandle(COMM_THREAD_HANDLE handle)
{
    COMM_UNUSED(handle);
    return COMM_NOSUPPORT;
}

inline int32 SetNativeThreadPriority(COMM_THREAD_HANDLE handle, int32 priority)
{
    int policy = 0;
    sched_param param = {};
    if (!ValidThreadHandle(handle) || pthread_getschedparam(handle, &policy, &param) != 0)
    {
        return RET_ERROR;
    }
    param.sched_priority = priority;
    return pthread_setschedparam(handle, policy, &param) == 0 ? RET_OK : RET_ERROR;
}

inline int32 SetPortableThreadPriority(COMM_THREAD_HANDLE handle, ThreadPriority priority)
{
    const int level = static_cast<int>(priority);
    if (level < 0 || level > 4)
    {
        return RET_ERROR;
    }
    int policy = 0;
    sched_param param = {};
    if (!ValidThreadHandle(handle) || pthread_getschedparam(handle, &policy, &param) != 0)
    {
        return RET_ERROR;
    }
    const int low = sched_get_priority_min(policy);
    const int high = sched_get_priority_max(policy);
    if (low == -1 || high == -1)
    {
        return COMM_NOSUPPORT;
    }
    // Non-real-time policies usually have exactly one native priority.
    if (low == high && priority != ThreadPriority::kNormal)
    {
        return COMM_NOSUPPORT;
    }
    param.sched_priority = static_cast<int>(low + (static_cast<int64>(high) - low) * level / 4);
    return pthread_setschedparam(handle, policy, &param) == 0 ? RET_OK : RET_ERROR;
}

inline int32 SetThreadScheduling(COMM_THREAD_HANDLE handle, int32 policy)
{
    if (!ValidThreadHandle(handle))
    {
        return RET_ERROR;
    }
    const int low = sched_get_priority_min(policy);
    const int high = sched_get_priority_max(policy);
    int old_policy = 0;
    sched_param param = {};
    if (low == -1 || high == -1 || pthread_getschedparam(handle, &old_policy, &param) != 0)
    {
        return RET_ERROR;
    }
    if (param.sched_priority < low || param.sched_priority > high)
    {
        param.sched_priority = low;
    }
    return pthread_setschedparam(handle, policy, &param) == 0 ? RET_OK : RET_ERROR;
}

inline void ExitThread()
{
    pthread_exit(nullptr);
}

inline COMM_THREAD_HANDLE CurrentThreadHandle()
{
    return pthread_self();
}

inline uint64 CurrentThreadId()
{
#if defined(COMM_OS_APPLE)
    uint64 id = 0;
    return pthread_threadid_np(nullptr, &id) == 0 ? id : 0;
#else
    const long id = syscall(SYS_gettid);
    return id > 0 ? static_cast<uint64>(id) : 0;
#endif
}

inline bool SetCurrentThreadName(const char* name)
{
#if defined(COMM_OS_APPLE)
    return pthread_setname_np(name) == 0;
#else
    char name_buffer[16] = {};
    std::size_t length = 0;
    while (length < sizeof(name_buffer) - 1 && name[length] != '\0')
    {
        name_buffer[length] = name[length];
        ++length;
    }
    // If the cut lands inside a UTF-8 character, drop that partial character.
    while (length != 0 && (static_cast<unsigned char>(name[length]) & 0xC0U) == 0x80U)
    {
        name_buffer[--length] = '\0';
    }
    return pthread_setname_np(pthread_self(), name_buffer) == 0;
#endif
}

using NativeTlsKey = pthread_key_t;

inline bool CreateTlsKey(NativeTlsKey& key, void (*destroy)(void*))
{
    return pthread_key_create(&key, destroy) == 0;
}

inline bool SetTlsKey(NativeTlsKey key, void* value)
{
    return pthread_setspecific(key, value) == 0;
}

inline void* GetTlsKey(NativeTlsKey key)
{
    return pthread_getspecific(key);
}

inline bool DestroyTlsKey(NativeTlsKey key)
{
    return pthread_key_delete(key) == 0;
}

inline uint32 CreateLegacyTls()
{
    NativeTlsKey key = {};
    if (!CreateTlsKey(key, nullptr))
    {
        return COMM_INVALID_TLS;
    }
    if (static_cast<uint64>(key) >= COMM_INVALID_TLS)
    {
        DestroyTlsKey(key);
        return COMM_INVALID_TLS;
    }
    return static_cast<uint32>(key);
}

inline bool SetLegacyTls(uint32 key, void* value)
{
    return SetTlsKey(static_cast<NativeTlsKey>(key), value);
}

inline void* GetLegacyTls(uint32 key)
{
    return GetTlsKey(static_cast<NativeTlsKey>(key));
}

inline bool DestroyLegacyTls(uint32 key)
{
    return DestroyTlsKey(static_cast<NativeTlsKey>(key));
}

}
}

#endif
