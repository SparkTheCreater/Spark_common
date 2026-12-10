#ifndef __COMM_LOCK_H__
#define __COMM_LOCK_H__

#include "comm_platform.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

template <typename T>
class ScopeGuard
{
public:
    ScopeGuard(T& mutex)
        : m_mutex(mutex)
    {
        m_mutex.lock();
    }

    ~ScopeGuard()
    {
        m_mutex.unlock();
    }

private:
    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    T& m_mutex;
};

typedef ScopeGuard<std::mutex> LockGuard;

namespace comm
{

class Mutex
{
public:
    void Lock()
    {
        m_mutex.lock();
    }

    bool TryLock()
    {
        return m_mutex.try_lock();
    }

    void Unlock()
    {
        m_mutex.unlock();
    }

    void lock()
    {
        Lock();
    }

    void unlock()
    {
        Unlock();
    }

    std::mutex& Native()
    {
        return m_mutex;
    }

private:
    std::mutex m_mutex;
};

class RecursiveMutex
{
public:
    void Lock()
    {
        m_mutex.lock();
    }

    bool TryLock()
    {
        return m_mutex.try_lock();
    }

    void Unlock()
    {
        m_mutex.unlock();
    }

    void lock()
    {
        Lock();
    }

    void unlock()
    {
        Unlock();
    }

    std::recursive_mutex& Native()
    {
        return m_mutex;
    }

private:
    std::recursive_mutex m_mutex;
};

// Non-recursive. Once a writer queues, new readers cannot enter.
class RWLock
{
public:
    void LockRead()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_readers.wait(lock, [this]
        {
            return CanRead();
        }
        );
        ++m_active_readers;
    }

    bool TryLockRead()
    {
        std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
        if (!lock || !CanRead())
        {
            return false;
        }
        ++m_active_readers;
        return true;
    }

    void UnlockRead()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (--m_active_readers == 0 && m_waiting_writers != 0)
        {
            m_writers.notify_one();
        }
    }

    void LockWrite()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        ++m_waiting_writers;
        m_writers.wait(lock, [this]
        {
            return CanWrite();
        }
        );
        --m_waiting_writers;
        m_active_writer = true;
    }

    bool TryLockWrite()
    {
        std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
        if (!lock || m_waiting_writers != 0 || !CanWrite())
        {
            return false;
        }
        m_active_writer = true;
        return true;
    }

    void UnlockWrite()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_active_writer = false;
        if (m_waiting_writers != 0)
        {
            m_writers.notify_one();
        }
        else
        {
            m_readers.notify_all();
        }
    }

private:
    bool CanRead() const
    {
        return !m_active_writer && m_waiting_writers == 0;
    }

    bool CanWrite() const
    {
        return !m_active_writer && m_active_readers == 0;
    }

    std::mutex m_mutex;
    std::condition_variable m_readers;
    std::condition_variable m_writers;
    unsigned m_active_readers = 0;
    unsigned m_waiting_writers = 0;
    bool m_active_writer = false;
};

class ReadLockGuard
{
public:
    explicit ReadLockGuard(RWLock& lock) : m_lock(lock)
    {
        m_lock.LockRead();
    }

    ~ReadLockGuard()
    {
        m_lock.UnlockRead();
    }

    ReadLockGuard(const ReadLockGuard&) = delete;
    ReadLockGuard& operator=(const ReadLockGuard&) = delete;

private:
    RWLock& m_lock;
};

class WriteLockGuard
{
public:
    explicit WriteLockGuard(RWLock& lock) : m_lock(lock)
    {
        m_lock.LockWrite();
    }

    ~WriteLockGuard()
    {
        m_lock.UnlockWrite();
    }

    WriteLockGuard(const WriteLockGuard&) = delete;
    WriteLockGuard& operator=(const WriteLockGuard&) = delete;

private:
    RWLock& m_lock;
};

class ConditionVariable
{
public:
    void NotifyOne()
    {
        m_cv.notify_one();
    }

    void NotifyAll()
    {
        m_cv.notify_all();
    }

    // Like std::condition_variable, waits without a predicate can wake spuriously.
    void Wait(std::unique_lock<std::mutex>& lock)
    {
        m_cv.wait(lock);
    }

    template <typename Predicate>
    void Wait(std::unique_lock<std::mutex>& lock, Predicate pred)
    {
        m_cv.wait(lock, std::move(pred));
    }

    std::cv_status WaitFor(std::unique_lock<std::mutex>& lock, uint32 timeout_ms)
    {
        if (timeout_ms == INFINITE)
        {
            Wait(lock);
            return std::cv_status::no_timeout;
        }
        return m_cv.wait_until(lock, Deadline(timeout_ms));
    }

    template <typename Predicate>
    bool WaitFor(std::unique_lock<std::mutex>& lock, uint32 timeout_ms, Predicate pred)
    {
        if (timeout_ms == INFINITE)
        {
            Wait(lock, std::move(pred));
            return true;
        }
        return m_cv.wait_until(lock, Deadline(timeout_ms), std::move(pred));
    }

private:
    static std::chrono::steady_clock::time_point Deadline(uint32 timeout_ms)
    {
        return std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    }

    std::condition_variable m_cv;
};

class Event
{
public:
    explicit Event(bool manual_reset = false, bool initially_signaled = false)
        : m_manual_reset(manual_reset), m_signaled(initially_signaled)
    {
    }

    void Set()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_signaled = true;
        if (m_manual_reset)
        {
            // Release current waiters even if Reset runs before they reacquire the lock.
            ++m_generation;
            m_cv.notify_all();
        }
        else
        {
            m_cv.notify_one();
        }
    }

    void Reset()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_signaled = false;
    }

    void Wait()
    {
        WaitFor(INFINITE);
    }

    bool WaitFor(uint32 timeout_ms)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_signaled && timeout_ms == 0)
        {
            return false;
        }
        const uint64 generation = m_generation;
        const auto ready = [this, generation]
        {
            return m_signaled || m_generation != generation;
        }
        ;
        if (timeout_ms == INFINITE)
        {
            m_cv.wait(lock, ready);
        }
        else if (!m_cv.wait_until(lock, std::chrono::steady_clock::now() +
                                 std::chrono::milliseconds(timeout_ms), ready))
        {
            return false;
        }
        if (!m_manual_reset)
        {
            m_signaled = false;
        }
        return true;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_cv;
    const bool m_manual_reset;
    bool m_signaled;
    uint64 m_generation = 0;
};

class OnceFlag
{
public:
    template <typename Fn, typename... Args>
    friend void CallOnce(OnceFlag& flag, Fn&& fn, Args&&... args);

private:
    std::once_flag m_flag;
};

template <typename Fn, typename... Args>
inline void CallOnce(OnceFlag& flag, Fn&& fn, Args&&... args)
{
    std::call_once(flag.m_flag, std::forward<Fn>(fn), std::forward<Args>(args)...);
}

}

#endif