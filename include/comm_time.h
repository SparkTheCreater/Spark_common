#ifndef __COMM_TIME_H__
#define __COMM_TIME_H__

#include "comm_platform.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>
#include <string>
#include <thread>

class Time
{
public:
    /**
     * Get current time in microseconds since epoch (1970-01-01 00:00:00 UTC)
     * @return int64 timestamp in microseconds
     */
    static int64 TimeNow()
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The legacy 32-bit tick wraps; subtract ticks as uint32 for short intervals.
    static uint32 GetTimeTick()
    {
        return static_cast<uint32>(GetTimeTick64());
    }

    static uint64 GetTimeTick64()
    {
        return MonotonicMs();
    }

    static uint64 MonotonicNs()
    {
        return Monotonic<std::chrono::nanoseconds>();
    }

    static uint64 MonotonicUs()
    {
        return Monotonic<std::chrono::microseconds>();
    }

    static uint64 MonotonicMs()
    {
        return Monotonic<std::chrono::milliseconds>();
    }

    static void SleepMs(uint32 ms)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }

    static void SleepUs(uint64 us)
    {
        // Bound each chunk so the library can safely convert it to native clock ticks.
        const uint64 chunk_us = 24ULL * 60 * 60 * 1000000;
        while (us > chunk_us)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(chunk_us));
            us -= chunk_us;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(us));
    }

    static bool LocalTime(int64 unix_sec, struct tm& out_tm)
    {
        std::time_t value = 0;
        struct tm result = {};
        if (!ToTimeT(unix_sec, value))
        {
            return false;
        }
#if defined(COMM_OS_WINDOWS)
        if (::localtime_s(&result, &value) != 0)
#else
        if (::localtime_r(&value, &result) == nullptr)
#endif
        {
            return false;
        }
        out_tm = result;
        return true;
    }

    static bool UtcTime(int64 unix_sec, struct tm& out_tm)
    {
        std::time_t value = 0;
        struct tm result = {};
        if (!ToTimeT(unix_sec, value))
        {
            return false;
        }
#if defined(COMM_OS_WINDOWS)
        if (::gmtime_s(&result, &value) != 0)
#else
        if (::gmtime_r(&value, &result) == nullptr)
#endif
        {
            return false;
        }
        out_tm = result;
        return true;
    }

    // UTC has a Z suffix; local time includes its numeric UTC offset.
    static std::string FormatIso8601(int64 unix_sec, bool utc = true)
    {
        struct tm universal = {};
        struct tm local = {};
        if (!UtcTime(unix_sec, universal) || (!utc && !LocalTime(unix_sec, local)))
        {
            return std::string();
        }
        const struct tm& civil = utc ? universal : local;
        if (civil.tm_year < -1900 || civil.tm_year > 8099)
        {
            return std::string();
        }
        char buffer[32];
        char zone[8] = "Z";
        if (!utc)
        {
            // Same instant: only compare year to determine direction at New Year.
            const int days = local.tm_year == universal.tm_year ?
                local.tm_yday - universal.tm_yday : (local.tm_year > universal.tm_year ? 1 : -1);
            const int offset = days * 24 * 60 + (local.tm_hour - universal.tm_hour) * 60 +
                local.tm_min - universal.tm_min;
            const int magnitude = offset < 0 ? -offset : offset;
            const int n = std::snprintf(zone, sizeof(zone), "%c%02d:%02d",
                                        offset < 0 ? '-' : '+', magnitude / 60, magnitude % 60);
            if (n != 6)
            {
                return std::string();
            }
        }
        const int n = std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d%s",
                                    civil.tm_year + 1900, civil.tm_mon + 1, civil.tm_mday,
                                    civil.tm_hour, civil.tm_min, civil.tm_sec, zone);
        if (n < 0 || static_cast<std::size_t>(n) >= sizeof(buffer))
        {
            return std::string();
        }
        return std::string(buffer);
    }

private:
    template <typename Duration>
    static uint64 Monotonic()
    {
        return static_cast<uint64>(std::chrono::duration_cast<Duration>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    static bool ToTimeT(int64 unix_sec, std::time_t& value)
    {
#if defined(COMM_OS_WINDOWS)
        // The secure CRT accepts the Unix epoch through 3000-12-31T23:59:59Z.
        if (unix_sec < 0 || unix_sec > 32535215999LL)
        {
            return false;
        }
#else
        if (!std::numeric_limits<std::time_t>::is_signed && unix_sec < 0)
        {
            return false;
        }
#endif
        value = static_cast<std::time_t>(unix_sec);
        return static_cast<int64>(value) == unix_sec;
    }
};

namespace comm
{

// Starts on construction. Start resumes, Reset stops and clears, Restart clears and starts.
class Stopwatch
{
public:
    Stopwatch() : m_started(Clock::now()), m_elapsed(Clock::duration::zero()), m_running(true)
    {
    }

    void Start()
    {
        if (!m_running)
        {
            m_started = Clock::now();
            m_running = true;
        }
    }

    void Stop()
    {
        if (m_running)
        {
            m_elapsed += Clock::now() - m_started;
            m_running = false;
        }
    }

    void Reset()
    {
        m_elapsed = Clock::duration::zero();
        m_running = false;
    }

    void Restart()
    {
        Reset();
        Start();
    }

    bool IsRunning() const
    {
        return m_running;
    }

    uint64 ElapsedNs() const
    {
        return Elapsed<std::chrono::nanoseconds>();
    }

    uint64 ElapsedUs() const
    {
        return Elapsed<std::chrono::microseconds>();
    }

    uint64 ElapsedMs() const
    {
        return Elapsed<std::chrono::milliseconds>();
    }

private:
    using Clock = std::chrono::steady_clock;

    template <typename Duration>
    uint64 Elapsed() const
    {
        const auto elapsed = m_elapsed + (m_running ? Clock::now() - m_started : Clock::duration::zero());
        return static_cast<uint64>(std::chrono::duration_cast<Duration>(elapsed).count());
    }

    Clock::time_point m_started;
    Clock::duration m_elapsed;
    bool m_running;
};

}

#endif
