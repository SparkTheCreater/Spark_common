
/*! 
	\file comm_select.h
	\brief comm Select Manager.
*/

#ifndef __COMM_SELECT_H__
#define __COMM_SELECT_H__

#include "comm_types.h"

#if defined(COMM_OS_POSIX)
#include <cerrno>
#include <chrono>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

class Select
{
public:
    static int32 SelectEx(int32 maxfd, fd_set* readfds, fd_set* writefds, fd_set* exceptfds, struct timeval* timeout)
    {
#if defined(COMM_OS_WINDOWS)
        return ::select(maxfd, readfds, writefds, exceptfds, timeout);
#else
        typedef std::chrono::steady_clock Clock;
        typedef std::chrono::microseconds Micros;
        const int64 micros_per_sec = 1000000;
        Clock::time_point deadline;
        if (timeout)
        {
            const Clock::time_point now = Clock::now();
            const int64 max_us = std::chrono::duration_cast<Micros>(Clock::time_point::max() - now).count();
            if (timeout->tv_sec < 0 || timeout->tv_usec < 0 || timeout->tv_usec > max_us ||
                timeout->tv_sec > (max_us - timeout->tv_usec) / micros_per_sec)
            {
                errno = EINVAL;
                return RET_ERROR;
            }
            deadline = now + Micros(timeout->tv_sec * micros_per_sec + timeout->tv_usec);
        }

        const fd_set saved_read = readfds ? *readfds : fd_set();
        const fd_set saved_write = writefds ? *writefds : fd_set();
        const fd_set saved_except = exceptfds ? *exceptfds : fd_set();
        for (;;)
        {
            timeval remaining = {};
            if (timeout)
            {
                SetRemaining(deadline, remaining);
            }
            const int ret = ::select(maxfd, readfds, writefds, exceptfds, timeout ? &remaining : nullptr);
            const int error = errno;
            if (timeout)
            {
                SetRemaining(deadline, *timeout);
            }
            if (ret != -1 || error != EINTR)
            {
                errno = error;
                return ret;
            }
            // Some systems may modify the sets on interruption as well.
            const bool expired = timeout && timeout->tv_sec == 0 && timeout->tv_usec == 0;
            if (readfds)
            {
                *readfds = expired ? fd_set() : saved_read;
            }
            if (writefds)
            {
                *writefds = expired ? fd_set() : saved_write;
            }
            if (exceptfds)
            {
                *exceptfds = expired ? fd_set() : saved_except;
            }
            if (expired)
            {
                return 0;
            }
        }
#endif
    }

    static int32 IsSet(int32 fd, fd_set* set)
    {
#if defined(COMM_OS_WINDOWS)
        return IsSet(static_cast<COMM_SOCK_T>(static_cast<uint32>(fd)), set);
#else
        return set && fd >= 0 && fd < FD_SETSIZE ? FD_ISSET(fd, set) : 0;
#endif
    }

#if defined(COMM_OS_WINDOWS)
    static int32 IsSet(COMM_SOCK_T fd, fd_set* set)
    {
        return set ? FD_ISSET(fd, set) : 0;
    }
#else
private:
    static void SetRemaining(std::chrono::steady_clock::time_point deadline, timeval& out)
    {
        const auto remaining = deadline - std::chrono::steady_clock::now();
        int64 micros = 0;
        if (remaining > std::chrono::steady_clock::duration::zero())
        {
            const auto rounded = std::chrono::duration_cast<std::chrono::microseconds>(remaining);
            micros = rounded.count() + (rounded < remaining ? 1 : 0);
        }
        out.tv_sec = static_cast<decltype(out.tv_sec)>(micros / 1000000);
        out.tv_usec = static_cast<decltype(out.tv_usec)>(micros % 1000000);
    }
#endif
};

#endif
