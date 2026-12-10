
/*! 
	\file comm_select.h
	\brief comm Select Manager.
*/

#ifndef __COMM_SELECT_H__
#define __COMM_SELECT_H__

#include "comm_types.h"

#if defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#include <errno.h>
#elif defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

class Select
{
public:
    static int32 SelectEx(int32 maxfd, fd_set* readfds, fd_set* writefds, fd_set* exceptfds, struct timeval* timeout)
    {
#if defined(_WIN32)
        // Windows select ignores the first argument (nfds)
        // However, for compatibility with Berkeley sockets, it's often included.
        return ::select(maxfd, readfds, writefds, exceptfds, timeout);
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
        int ret = 0;
        do {
            ret = ::select(maxfd, readfds, writefds, exceptfds, timeout);
        } while (ret == -1 && errno == EINTR); // Handle interrupted system call
        return ret;
#else
        return -1; // Not implemented for other platforms yet
#endif
    }
    
    // Helper to check if fd is set, wrapping FD_ISSET
    static int32 IsSet(int32 fd, fd_set* set)
    {
        if (set == nullptr) return 0;
        return FD_ISSET(fd, set);
    }
};

#endif
