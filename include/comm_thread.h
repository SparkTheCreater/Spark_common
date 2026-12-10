#ifndef __COMM_THREAD_H__
#define __COMM_THREAD_H__

#include "comm_types.h"

#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

#define COMM_INVALID_TLS (0xFFFFFFFF)

typedef void* (CALLBACK *COMM_THREAD_START_ROUTINE)(void*);

namespace comm
{

enum class ThreadPriority
{
    kLowest,
    kBelowNormal,
    kNormal,
    kAboveNormal,
    kHighest
};

}

#if defined(COMM_OS_WINDOWS)
#include "detail/comm_thread_win.h"
#else
#include "detail/comm_thread_posix.h"
#endif

class Thread
{
public:
    static COMM_THREAD_HANDLE Create(COMM_THREAD_START_ROUTINE StartAddress, void* Params, uint32 StackSize = 0,
                                    bool IsSuspend = false, int32 Priority = 0, int32 SchedPolicy = 0)
    {
        return comm::detail::CreateThreadHandle(StartAddress, Params, StackSize, IsSuspend, Priority, SchedPolicy);
    }

    static bool CreateDetached(COMM_THREAD_START_ROUTINE StartAddress, void* Params, uint32 StackSize = 0)
    {
        return comm::detail::CreateDetachedThread(StartAddress, Params, StackSize);
    }

    static int32 Wait(COMM_THREAD_HANDLE ThreadHandle)
    {
        return comm::detail::JoinThread(ThreadHandle);
    }

    static int32 Suspend(COMM_THREAD_HANDLE ThreadHandle)
    {
        return comm::detail::SuspendThreadHandle(ThreadHandle);
    }

    static int32 Resume(COMM_THREAD_HANDLE ThreadHandle)
    {
        return comm::detail::ResumeThreadHandle(ThreadHandle);
    }

    // Priority is expressed in the platform's native units.
    static int32 SetPriority(COMM_THREAD_HANDLE ThreadHandle, int32 Priority)
    {
        return comm::detail::SetNativeThreadPriority(ThreadHandle, Priority);
    }

    static int32 SetSchedPolicy(COMM_THREAD_HANDLE ThreadHandle, int32 SchedPolicy)
    {
        return comm::detail::SetThreadScheduling(ThreadHandle, SchedPolicy);
    }

    static int32 Exit()
    {
        comm::detail::ExitThread();
        return RET_OK;
    }

    // Retains the legacy handle semantics (a pseudo-handle on Windows).
    static COMM_THREAD_HANDLE GetSelfId()
    {
        return comm::detail::CurrentThreadHandle();
    }

    static uint64 GetCurrentThreadId()
    {
        return comm::detail::CurrentThreadId();
    }

    static bool SetName(const char* name)
    {
        return name != nullptr && comm::detail::SetCurrentThreadName(name);
    }

    static void YieldThread()
    {
        std::this_thread::yield();
    }

    // std::thread reports zero when the value is unknown; return at least one.
    static uint32 HardwareConcurrency()
    {
        const unsigned count = std::thread::hardware_concurrency();
        return count == 0 ? 1U : static_cast<uint32>(count);
    }
};

class ThreadTls
{
public:
    static uint32 Create()
    {
        return comm::detail::CreateLegacyTls();
    }

    static int32 SetValue(uint32 hTls, void* pVal)
    {
        return hTls != COMM_INVALID_TLS && comm::detail::SetLegacyTls(hTls, pVal) ? RET_OK : RET_ERROR;
    }

    static void* GetValue(uint32 hTls)
    {
        return hTls == COMM_INVALID_TLS ? nullptr : comm::detail::GetLegacyTls(hTls);
    }

    static int32 Destroy(uint32 hTls)
    {
        return hTls != COMM_INVALID_TLS && comm::detail::DestroyLegacyTls(hTls) ? RET_OK : RET_ERROR;
    }
};

namespace comm
{

inline int32 SetThreadPriority(COMM_THREAD_HANDLE handle, ThreadPriority priority)
{
    return detail::SetPortableThreadPriority(handle, priority);
}

// The key must outlive the threads that use it. The optional callback runs at thread exit
// for non-null values; replacing a value does not run the callback.
class ThreadLocalKey
{
public:
    using Destructor = void (CALLBACK *)(void*);

    explicit ThreadLocalKey(Destructor destroy = nullptr) noexcept
        : m_key(), m_valid(detail::CreateTlsKey(m_key, destroy))
    {
    }

    ~ThreadLocalKey()
    {
        Release();
    }

    ThreadLocalKey(ThreadLocalKey&& other) noexcept : m_key(other.m_key), m_valid(other.m_valid)
    {
        other.m_valid = false;
    }

    ThreadLocalKey& operator=(ThreadLocalKey&& other) noexcept
    {
        if (this != &other)
        {
            Release();
            m_key = other.m_key;
            m_valid = other.m_valid;
            other.m_valid = false;
        }
        return *this;
    }

    ThreadLocalKey(const ThreadLocalKey&) = delete;
    ThreadLocalKey& operator=(const ThreadLocalKey&) = delete;

    bool IsValid() const
    {
        return m_valid;
    }

    bool SetValue(void* value)
    {
        return m_valid && detail::SetTlsKey(m_key, value);
    }

    void* GetValue() const
    {
        return m_valid ? detail::GetTlsKey(m_key) : nullptr;
    }

private:
    void Release() noexcept
    {
        if (m_valid)
        {
            detail::DestroyTlsKey(m_key);
        }
    }

    detail::NativeTlsKey m_key;
    bool m_valid;
};

// Owns one T per thread. Join other users before destroying this object.
template <typename T>
class ThreadLocal
{
public:
    ThreadLocal() noexcept : m_key(&DestroyValue)
    {
    }

    ~ThreadLocal()
    {
        Reset();
    }

    ThreadLocal(const ThreadLocal&) = delete;
    ThreadLocal& operator=(const ThreadLocal&) = delete;

    bool IsValid() const
    {
        return m_key.IsValid();
    }

    T* Get() const
    {
        return static_cast<T*>(m_key.GetValue());
    }

    bool Set(const T& value)
    {
        return Emplace(value);
    }

    bool Set(T&& value)
    {
        return Emplace(std::move(value));
    }

    template <typename... Args>
    bool Emplace(Args&&... args)
    {
        if (!IsValid())
        {
            return false;
        }
        std::unique_ptr<T> value(new (std::nothrow) T(std::forward<Args>(args)...));
        if (!value)
        {
            return false;
        }
        T* old = Get();
        if (!m_key.SetValue(value.get()))
        {
            return false;
        }
        value.release();
        delete old;
        return true;
    }

    bool Reset()
    {
        T* old = Get();
        if (old == nullptr)
        {
            return IsValid();
        }
        if (!m_key.SetValue(nullptr))
        {
            return false;
        }
        delete old;
        return true;
    }

private:
    static void CALLBACK DestroyValue(void* value)
    {
        delete static_cast<T*>(value);
    }

    ThreadLocalKey m_key;
};

namespace detail
{

template <std::size_t... Indices>
struct ThreadIndices
{
};

template <std::size_t N, std::size_t... Indices>
struct MakeThreadIndices : MakeThreadIndices<N - 1, N - 1, Indices...>
{
};

template <std::size_t... Indices>
struct MakeThreadIndices<0, Indices...> : ThreadIndices<Indices...>
{
};

template <typename Fn, typename... Args>
inline void InvokeThreadCallable(std::false_type, Fn&& fn, Args&&... args)
{
    std::forward<Fn>(fn)(std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
inline void InvokeThreadCallable(std::true_type, Fn&& fn, Args&&... args)
{
    std::mem_fn(fn)(std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
struct ScopedThreadCall
{
    template <typename F, typename... A>
    explicit ScopedThreadCall(F&& fn, A&&... args) : values(std::forward<F>(fn), std::forward<A>(args)...)
    {
    }

    static void* CALLBACK Run(void* data)
    {
        std::unique_ptr<ScopedThreadCall> call(static_cast<ScopedThreadCall*>(data));
        call->Invoke(MakeThreadIndices<sizeof...(Args)>());
        return nullptr;
    }

    template <std::size_t... Indices>
    void Invoke(ThreadIndices<Indices...>)
    {
        InvokeThreadCallable(std::is_member_pointer<Fn>(),
                             std::get<0>(std::move(values)), std::get<Indices + 1>(std::move(values))...);
    }

    std::tuple<Fn, Args...> values;
};

}

// Join on destruction. The running thread must not destroy its own ScopedThread.
class ScopedThread
{
public:
    ScopedThread() noexcept : m_handle(COMM_INVALID_THREAD)
    {
    }

    ~ScopedThread()
    {
        JoinOwnedThread();
    }

    ScopedThread(ScopedThread&& other) noexcept : m_handle(other.m_handle)
    {
        other.m_handle = COMM_INVALID_THREAD;
    }

    ScopedThread& operator=(ScopedThread&& other) noexcept
    {
        if (this != &other)
        {
            JoinOwnedThread();
            m_handle = other.m_handle;
            other.m_handle = COMM_INVALID_THREAD;
        }
        return *this;
    }

    ScopedThread(const ScopedThread&) = delete;
    ScopedThread& operator=(const ScopedThread&) = delete;

    // Returns false if already joinable, allocation fails, or the OS cannot create a thread.
    template <typename Fn, typename... Args>
    bool Start(Fn&& fn, Args&&... args)
    {
        if (Joinable())
        {
            return false;
        }
        using Call = detail::ScopedThreadCall<typename std::decay<Fn>::type, typename std::decay<Args>::type...>;
        Call* call = new (std::nothrow) Call(std::forward<Fn>(fn), std::forward<Args>(args)...);
        if (call == nullptr)
        {
            return false;
        }
        m_handle = Thread::Create(&Call::Run, call);
        if (!Joinable())
        {
            delete call;
            return false;
        }
        return true;
    }

    bool Joinable() const noexcept
    {
        return m_handle != COMM_INVALID_THREAD;
    }

    bool Join() noexcept
    {
        if (!Joinable() || Thread::Wait(m_handle) != RET_OK)
        {
            return false;
        }
        m_handle = COMM_INVALID_THREAD;
        return true;
    }

private:
    void JoinOwnedThread() noexcept
    {
        if (Joinable() && !Join())
        {
            std::terminate();
        }
    }

    COMM_THREAD_HANDLE m_handle;
};

}

#endif
