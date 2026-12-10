
/*! 
	\file comm_time.h
	\brief comm Time Manager.
*/

#ifndef __COMM_TIME_H__
#define __COMM_TIME_H__

#include "comm_types.h"

#if defined(_WIN32)
#include <windows.h>
#include <sys/timeb.h>
#include <time.h>
#else
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#endif

#include <stdio.h>
#include <string.h>

class Time
{
public:
    /**
     * Get current time in microseconds since epoch (1970-01-01 00:00:00 UTC)
     * @return int64 timestamp in microseconds
     */
    static int64 TimeNow()
    {
#if defined(_WIN32)
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER li;
        li.LowPart = ft.dwLowDateTime;
        li.HighPart = ft.dwHighDateTime;
        // Windows file time starts from 1601-01-01, unit is 100ns
        // Unix epoch starts from 1970-01-01
        // Difference is 116444736000000000 (100ns units)
        return (int64)((li.QuadPart - 116444736000000000LL) / 10);
#else
        struct timeval tv;
        gettimeofday(&tv, NULL);
        return (int64)tv.tv_sec * 1000000 + tv.tv_usec;
#endif
    }

    /**
     * Get milliseconds tick count since system start (monotonic if possible)
     * @return uint32 milliseconds
     */
    static uint32 GetTimeTick()
    {
#if defined(_WIN32)
        return GetTickCount();
#else
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint32)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
#endif
    }

    /**
     * Sleep for milliseconds
     * @param ms milliseconds to sleep
     */
    static void SleepMs(uint32 ms)
    {
#if defined(_WIN32)
        ::Sleep(ms);
#else
        usleep(ms * 1000);
#endif
    }
};

#endif
