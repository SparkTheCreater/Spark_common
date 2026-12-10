/*! 
	\file comm_semaphore.h
	\brief comm Semaphore Manager.
    \warning TODO:多平台兼容的semaphore，未实现#if defined(__APPLE__)情况
*/

#ifndef __COMM_SEMAPHORE_H__
#define __COMM_SEMAPHORE_H__

#include "comm_types.h"

#if defined(__linux__) || defined(OS_POSIX)
#include <semaphore.h>
#include <time.h>
#include <errno.h>
#endif

class Semaphore
{
public:
    explicit Semaphore(uint32 initial_count = 0)
    {
#if defined(__linux__) || defined(OS_POSIX)
        sem_init(&m_sem, 0, initial_count);
#endif
    }

    ~Semaphore()
    {
#if defined(__linux__) || defined(OS_POSIX)
        sem_destroy(&m_sem);
#endif
    }

    bool Wait(uint32 timeout_ms = INFINITE)
    {
#if defined(__linux__) || defined(OS_POSIX)
        if (timeout_ms == INFINITE)
        {
            int ret = 0;
            while ((ret = sem_wait(&m_sem)) == -1 && errno == EINTR);
            return ret == 0;
        }
        else
        {
            struct timespec ts = {0, 0};
            clock_gettime(CLOCK_REALTIME, &ts);
            uint64 nsec = (uint64)ts.tv_nsec + (uint64)timeout_ms * 1000000;
            ts.tv_sec += nsec / 1000000000;
            ts.tv_nsec = nsec % 1000000000;

            int ret = 0;
            while ((ret = sem_timedwait(&m_sem, &ts)) == -1 && errno == EINTR);
            return ret == 0;
        }
#else
        return false;
#endif
    }

    bool Post()
    {
#if defined(__linux__) || defined(OS_POSIX)
        return sem_post(&m_sem) == 0;
#else
        return false;
#endif
    }

private:
    Semaphore(const Semaphore&) = delete;
    Semaphore& operator=(const Semaphore&) = delete;

private:
#if defined(__linux__) || defined(OS_POSIX)
    sem_t m_sem;
#endif
};

#endif
