#ifndef __COMM_SEMAPHORE_H__
#define __COMM_SEMAPHORE_H__

#include "comm_platform.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

class Semaphore
{
public:
    explicit Semaphore(uint32 initial_count = 0) : Semaphore(initial_count, 0)
    {
    }

    // Zero disables the user-defined limit, but the count cannot exceed UINT32_MAX.
    Semaphore(uint32 initial_count, uint32 max_count)
        : m_max_count(max_count == 0 ? UINT32_MAX : max_count),
          m_count(initial_count > m_max_count ? m_max_count : initial_count)
    {
    }

    bool Wait(uint32 timeout_ms = INFINITE)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_count == 0)
        {
            if (timeout_ms == 0)
            {
                return false;
            }
            const auto ready = [this]
            {
                return m_count != 0;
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
        }
        --m_count;
        return true;
    }

    bool TryWait()
    {
        return Wait(0);
    }

    bool Post()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_count == m_max_count)
        {
            return false;
        }
        ++m_count;
        m_cv.notify_one();
        return true;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_cv;
    const uint32 m_max_count;
    uint32 m_count;
};

#endif
