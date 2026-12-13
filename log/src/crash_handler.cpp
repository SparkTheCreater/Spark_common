#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "internal/crash_handler.h"
#include "internal/stack_unwinder.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#endif
#endif

namespace comm_log
{

namespace
{

void CopyBoundedStr(char* dst, size_t cap, const char* src)
{
    if (!dst || cap == 0)
    {
        return;
    }
    if (!src)
    {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap)
    {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

#if defined(__linux__) || defined(__APPLE__)
struct SignalSpec
{
    int sig;
    const char* name;
};

const SignalSpec kHandledSignals[] = {
    {SIGSEGV, "SIGSEGV"},
    {SIGABRT, "SIGABRT"},
    {SIGBUS,  "SIGBUS"},
    {SIGFPE,  "SIGFPE"},
    {SIGILL,  "SIGILL"}
};

// 128 KB 静态备用栈同时满足 Linux（glibc >= 2.34）与 macOS（SIGSTKSZ = 128 KB）需求
#if defined(__GNUC__) || defined(__clang__)
__attribute__((aligned(16)))
#endif
char g_alt_stack[128 * 1024];

long SafeGetTid()
{
#if defined(__linux__) && defined(SYS_gettid)
    return ::syscall(SYS_gettid);
#elif defined(__APPLE__)
    uint64_t tid = 0;
    ::pthread_threadid_np(NULL, &tid);
    return static_cast<long>(tid);
#else
    return static_cast<long>(::getpid());
#endif
}

const char* SignalName(int sig)
{
    for (size_t i = 0; i < sizeof(kHandledSignals) / sizeof(kHandledSignals[0]); ++i)
    {
        if (kHandledSignals[i].sig == sig)
        {
            return kHandledSignals[i].name;
        }
    }
    return "UNKNOWN";
}

const char* SignalCodeDesc(int sig, int code)
{
    switch (sig)
    {
        case SIGSEGV:
            if (code == SEGV_MAPERR) return "address not mapped";
            if (code == SEGV_ACCERR) return "invalid permissions";
            break;
        case SIGBUS:
            if (code == BUS_ADRALN) return "invalid address alignment";
            if (code == BUS_ADRERR) return "nonexistent physical address";
            if (code == BUS_OBJERR) return "hardware error";
            break;
        case SIGFPE:
            if (code == FPE_INTDIV) return "integer divide by zero";
            if (code == FPE_INTOVF) return "integer overflow";
            if (code == FPE_FLTDIV) return "floating-point divide by zero";
            if (code == FPE_FLTOVF) return "floating-point overflow";
            if (code == FPE_FLTINV) return "floating-point invalid operation";
            break;
        case SIGILL:
            if (code == ILL_ILLOPC) return "illegal opcode";
            if (code == ILL_ILLOPN) return "illegal operand";
            if (code == ILL_ILLADR) return "illegal addressing mode";
            if (code == ILL_PRVOPC) return "privileged opcode";
            break;
        default:
            break;
    }
    if (code == SI_USER) return "sent by kill";
#if defined(SI_TKILL)
    if (code == SI_TKILL) return "sent by tkill";
#endif
    if (code == SI_QUEUE) return "sent by sigqueue";
    return "kernel/unknown";
}

void WriteAllFd(int fd, const char* data, size_t len)
{
    while (len > 0)
    {
        ssize_t n = ::write(fd, data, len);
        if (n < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return;
        }
        if (n == 0)
        {
            return;
        }
        data += n;
        len -= static_cast<size_t>(n);
    }
}
#elif defined(_WIN32)
long SafeGetTid()
{
    return static_cast<long>(::GetCurrentThreadId());
}

const char* WinExceptionName(DWORD code)
{
    switch (code)
    {
        case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
        case EXCEPTION_FLT_OVERFLOW:             return "EXCEPTION_FLT_OVERFLOW";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_INT_OVERFLOW:             return "EXCEPTION_INT_OVERFLOW";
        case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
        default:                                 return "UNKNOWN_EXCEPTION";
    }
}

void WriteAllWinHandle(HANDLE h, const char* data, size_t len)
{
    if (h == INVALID_HANDLE_VALUE || h == NULL)
    {
        return;
    }
    while (len > 0)
    {
        DWORD chunk = len > 65535U ? 65535U : static_cast<DWORD>(len);
        DWORD written = 0;
        if (!::WriteFile(h, data, chunk, &written, NULL) || written == 0)
        {
            return;
        }
        data += written;
        len -= static_cast<size_t>(written);
    }
}
#endif

#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
/**
 * 无堆分配、纯栈缓冲格式化写器（POSIX 下异步信号安全，Windows 下直接写 HANDLE）。
 */
class SafeWriter
{
public:
#if defined(_WIN32)
    explicit SafeWriter(HANDLE file_handle)
        : m_file_handle(file_handle)
        , m_used(0)
    {
    }
#else
    explicit SafeWriter(int file_fd)
        : m_file_fd(file_fd)
        , m_used(0)
    {
    }
#endif

    ~SafeWriter()
    {
        Flush();
    }

    void Flush()
    {
        if (m_used == 0)
        {
            return;
        }
#if defined(_WIN32)
        HANDLE stderr_h = ::GetStdHandle(STD_ERROR_HANDLE);
        WriteAllWinHandle(stderr_h, m_buf, m_used);
        if (m_file_handle != INVALID_HANDLE_VALUE && m_file_handle != stderr_h)
        {
            WriteAllWinHandle(m_file_handle, m_buf, m_used);
        }
#else
        WriteAllFd(STDERR_FILENO, m_buf, m_used);
        if (m_file_fd >= 0 && m_file_fd != STDERR_FILENO)
        {
            WriteAllFd(m_file_fd, m_buf, m_used);
        }
#endif
        m_used = 0;
    }

    void PutChar(char c)
    {
        if (m_used >= sizeof(m_buf))
        {
            Flush();
        }
        m_buf[m_used++] = c;
    }

    void PutStr(const char* s)
    {
        if (!s)
        {
            return;
        }
        while (*s != '\0')
        {
            PutChar(*s++);
        }
    }

    void PutDec(uint64 v)
    {
        char tmp[32];
        size_t n = 0;
        if (v == 0)
        {
            tmp[n++] = '0';
        }
        while (v > 0 && n < sizeof(tmp))
        {
            tmp[n++] = static_cast<char>('0' + (v % 10U));
            v /= 10U;
        }
        while (n > 0)
        {
            PutChar(tmp[--n]);
        }
    }

    void PutDecPad(uint64 v, size_t width)
    {
        char tmp[32];
        size_t n = 0;
        if (v == 0)
        {
            tmp[n++] = '0';
        }
        while (v > 0 && n < sizeof(tmp))
        {
            tmp[n++] = static_cast<char>('0' + (v % 10U));
            v /= 10U;
        }
        while (n < width)
        {
            PutChar('0');
            --width;
        }
        while (n > 0)
        {
            PutChar(tmp[--n]);
        }
    }

    void PutSigned(int64 v)
    {
        if (v < 0)
        {
            PutChar('-');
            PutDec(static_cast<uint64>(-(v + 1)) + 1ULL);
        }
        else
        {
            PutDec(static_cast<uint64>(v));
        }
    }

    void PutHex(uint64 v, size_t min_digits)
    {
        PutStr("0x");
        char tmp[20];
        size_t n = 0;
        if (v == 0)
        {
            tmp[n++] = '0';
        }
        while (v > 0 && n < sizeof(tmp))
        {
            unsigned d = static_cast<unsigned>(v & 0xfULL);
            tmp[n++] = static_cast<char>(d < 10U ? ('0' + d) : ('a' + d - 10U));
            v >>= 4;
        }
        while (n < min_digits)
        {
            PutChar('0');
            --min_digits;
        }
        while (n > 0)
        {
            PutChar(tmp[--n]);
        }
    }

    void PutTimestamp(int64 gmtoff_sec)
    {
        int64 epoch_sec = 0;
        uint64 ms = 0;
#if defined(_WIN32)
        FILETIME ft;
        ::GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER uli;
        uli.LowPart = ft.dwLowDateTime;
        uli.HighPart = ft.dwHighDateTime;
        static const uint64 kEpochDiff100Ns = 116444736000000000ULL;
        if (uli.QuadPart < kEpochDiff100Ns)
        {
            PutStr("0000-00-00 00:00:00.000");
            return;
        }
        uint64 total_ms = (uli.QuadPart - kEpochDiff100Ns) / 10000ULL;
        epoch_sec = static_cast<int64>(total_ms / 1000ULL);
        ms = total_ms % 1000ULL;
#else
        struct timespec ts;
        if (::clock_gettime(CLOCK_REALTIME, &ts) != 0)
        {
            PutStr("0000-00-00 00:00:00.000");
            return;
        }
        epoch_sec = static_cast<int64>(ts.tv_sec);
        ms = static_cast<uint64>(ts.tv_nsec / 1000000L);
#endif
        int64 local_sec = epoch_sec + gmtoff_sec;
        int64 days = local_sec / 86400;
        int64 rem = local_sec % 86400;
        if (rem < 0)
        {
            rem += 86400;
            --days;
        }

        // Howard Hinnant civil-from-days 纯整数日历转换（无查表、无 localtime_r 锁风险）
        int64 z = days + 719468;
        int64 era = (z >= 0 ? z : z - 146096) / 146097;
        uint64 doe = static_cast<uint64>(z - era * 146097);
        uint64 yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
        int64 year = static_cast<int64>(yoe) + era * 400;
        uint64 doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
        uint64 mp = (5U * doy + 2U) / 153U;
        uint64 day = doy - (153U * mp + 2U) / 5U + 1U;
        uint64 month = mp < 10U ? mp + 3U : mp - 9U;
        year += (month <= 2U ? 1 : 0);

        uint64 hour = static_cast<uint64>(rem) / 3600U;
        uint64 minute = (static_cast<uint64>(rem) % 3600U) / 60U;
        uint64 second = static_cast<uint64>(rem) % 60U;

        PutDecPad(year > 0 ? static_cast<uint64>(year) : 0ULL, 4);
        PutChar('-');
        PutDecPad(month, 2);
        PutChar('-');
        PutDecPad(day, 2);
        PutChar(' ');
        PutDecPad(hour, 2);
        PutChar(':');
        PutDecPad(minute, 2);
        PutChar(':');
        PutDecPad(second, 2);
        PutChar('.');
        PutDecPad(ms, 3);
    }

private:
#if defined(_WIN32)
    HANDLE m_file_handle;
#else
    int m_file_fd;
#endif
    size_t m_used;
    char m_buf[1024];
};
#endif

}

CrashHandler& CrashHandler::Instance()
{
    static CrashHandler inst;
    return inst;
}

CrashHandler::CrashHandler()
    : m_enabled(true)
    , m_installed(false)
    , m_crash_entered(0)
    , m_crash_tid(0)
    , m_fatal_tid(0)
    , m_gmtoff_sec(0)
    , m_resolver_ready(false)
#if defined(__linux__) || defined(__APPLE__)
    , m_has_alt_stack(false)
#elif defined(_WIN32)
    , m_old_filter(NULL)
#endif
{
    m_crash_path[0] = '\0';
    m_crash_backup_path[0] = '\0';
#if defined(__linux__) || defined(__APPLE__)
    memset(&m_old_alt_stack, 0, sizeof(m_old_alt_stack));
    memset(m_old_actions, 0, sizeof(m_old_actions));
    memset(m_old_action_valid, 0, sizeof(m_old_action_valid));
#endif
}

CrashHandler::~CrashHandler()
{
    Uninstall();
}

void CrashHandler::SetEnabled(bool enabled)
{
    m_enabled.store(enabled);
}

bool CrashHandler::IsEnabled() const
{
    return m_enabled.load();
}

void CrashHandler::PrepareCrashPathsLocked(const std::string& log_dir)
{
    m_crash_path[0] = '\0';
    m_crash_backup_path[0] = '\0';
    if (log_dir.empty())
    {
        return;
    }
    int n1 = snprintf(m_crash_path, sizeof(m_crash_path), "%s/crash.log", log_dir.c_str());
    int n2 = snprintf(m_crash_backup_path, sizeof(m_crash_backup_path), "%s/crash.log.1", log_dir.c_str());
    if (n1 < 0 || static_cast<size_t>(n1) >= sizeof(m_crash_path) ||
        n2 < 0 || static_cast<size_t>(n2) >= sizeof(m_crash_backup_path))
    {
        m_crash_path[0] = '\0';
        m_crash_backup_path[0] = '\0';
    }
}

void CrashHandler::UninstallLocked()
{
#if defined(__linux__) || defined(__APPLE__)
    if (m_installed.load())
    {
        for (size_t i = 0; i < kHandledSignalCount; ++i)
        {
            if (m_old_action_valid[i])
            {
                ::sigaction(kHandledSignals[i].sig, &m_old_actions[i], NULL);
                m_old_action_valid[i] = false;
            }
        }
        if (m_has_alt_stack)
        {
            stack_t cur_ss;
            memset(&cur_ss, 0, sizeof(cur_ss));
            if (::sigaltstack(NULL, &cur_ss) == 0 && cur_ss.ss_sp == g_alt_stack)
            {
                if ((m_old_alt_stack.ss_flags & SS_DISABLE) != 0)
                {
                    stack_t disable_ss;
                    memset(&disable_ss, 0, sizeof(disable_ss));
                    disable_ss.ss_flags = SS_DISABLE;
                    ::sigaltstack(&disable_ss, NULL);
                }
                else
                {
                    ::sigaltstack(&m_old_alt_stack, NULL);
                }
            }
            m_has_alt_stack = false;
        }
        m_installed.store(false);
    }
#elif defined(_WIN32)
    if (m_installed.load())
    {
        ::SetUnhandledExceptionFilter(m_old_filter);
        m_old_filter = NULL;
        m_installed.store(false);
    }
#endif
    m_log_dir.clear();
    m_crash_path[0] = '\0';
    m_crash_backup_path[0] = '\0';
}

void CrashHandler::Install(const std::string& log_dir)
{
    std::lock_guard<std::mutex> guard(m_mutex);

    if (!m_enabled.load())
    {
        UninstallLocked();
        return;
    }

    if (m_installed.load())
    {
        if (m_log_dir == log_dir)
        {
            return;
        }
        // 目录变化时先恢复处理器，再刷新路径与映射快照，避免与并发崩溃产生竞争
        UninstallLocked();
    }

#if defined(__linux__) || defined(__APPLE__)
    StackUnwinder::Warmup();
    m_resolver.Refresh();
    m_resolver_ready = true;

    time_t now = ::time(NULL);
    struct tm tm_local;
    if (::localtime_r(&now, &tm_local) != NULL)
    {
        m_gmtoff_sec = static_cast<int64>(tm_local.tm_gmtoff);
    }

    m_log_dir = log_dir;
    PrepareCrashPathsLocked(log_dir);

    m_crash_entered.store(0);
    m_crash_tid.store(0);

    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = g_alt_stack;
    ss.ss_size = sizeof(g_alt_stack);
    ss.ss_flags = 0;
    if (::sigaltstack(&ss, &m_old_alt_stack) == 0)
    {
        m_has_alt_stack = true;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = &CrashHandler::SignalEntry;
    // 不设置 SA_RESETHAND，确保多线程同时崩溃时后续线程进入等待而非直接被默认信号杀掉
    sa.sa_flags = SA_SIGINFO | (m_has_alt_stack ? SA_ONSTACK : 0);
    sigfillset(&sa.sa_mask);

    for (size_t i = 0; i < kHandledSignalCount; ++i)
    {
        m_old_action_valid[i] =
            (::sigaction(kHandledSignals[i].sig, &sa, &m_old_actions[i]) == 0);
    }
    m_installed.store(true);
#elif defined(_WIN32)
    StackUnwinder::Warmup();
    m_resolver.Refresh();
    m_resolver_ready = true;

    TIME_ZONE_INFORMATION tzi;
    memset(&tzi, 0, sizeof(tzi));
    DWORD tz_res = ::GetTimeZoneInformation(&tzi);
    LONG bias_min = tzi.Bias;
    if (tz_res == TIME_ZONE_ID_DAYLIGHT)
    {
        bias_min += tzi.DaylightBias;
    }
    else if (tz_res == TIME_ZONE_ID_STANDARD)
    {
        bias_min += tzi.StandardBias;
    }
    m_gmtoff_sec = -static_cast<int64>(bias_min) * 60;

    m_log_dir = log_dir;
    PrepareCrashPathsLocked(log_dir);

    m_crash_entered.store(0);
    m_crash_tid.store(0);

    m_old_filter = ::SetUnhandledExceptionFilter(&CrashHandler::UnhandledExceptionEntry);
    m_installed.store(true);
#else
    (void)log_dir;
#endif
}

void CrashHandler::Uninstall()
{
    std::lock_guard<std::mutex> guard(m_mutex);
    UninstallLocked();
}

bool CrashHandler::IsInstalled() const
{
    return m_installed.load();
}

void CrashHandler::MarkFatalAbortThread()
{
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    m_fatal_tid.store(SafeGetTid());
#endif
}

void CrashHandler::ClearFatalAbortThread()
{
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    m_fatal_tid.store(0);
#endif
}

COMM_LOG_NOINLINE
std::string CrashHandler::FormatCurrentBacktrace(const char* tag, size_t skip_frames)
{
    void* frames[kMaxCrashFrames];
    size_t count = StackUnwinder::Capture(frames, kMaxCrashFrames, skip_frames + 1);
    COMM_LOG_PREVENT_TAIL_CALL();

    ResolvedFrame resolved_frames[kMaxCrashFrames];
    char module_names[kMaxCrashFrames][96];
    char exe_name[96];
    exe_name[0] = '\0';

    {
        std::lock_guard<std::mutex> guard(m_mutex);
        if (!m_resolver_ready && !m_installed.load())
        {
            m_resolver.Refresh();
            m_resolver_ready = true;
        }
        CopyBoundedStr(exe_name, sizeof(exe_name),
                       m_resolver.ExeName()[0] ? m_resolver.ExeName() : "app");
        for (size_t i = 0; i < count; ++i)
        {
            uintptr_t addr = reinterpret_cast<uintptr_t>(frames[i]);
            m_resolver.Resolve(addr, resolved_frames[i]);
            if (resolved_frames[i].matched && resolved_frames[i].module_name)
            {
                CopyBoundedStr(module_names[i], sizeof(module_names[i]), resolved_frames[i].module_name);
                resolved_frames[i].module_name = module_names[i];
            }
            else
            {
                module_names[i][0] = '\0';
                resolved_frames[i].module_name = module_names[i];
            }
        }
    }

    std::string out;
    out.reserve(1024);
    char line[384];

    if (tag && tag[0] != '\0')
    {
        snprintf(line, sizeof(line), "Backtrace [%s] (%zu frames, unwinder=%s):\n",
                 tag, count, StackUnwinder::BackendName());
    }
    else
    {
        snprintf(line, sizeof(line), "Backtrace (%zu frames, unwinder=%s):\n",
                 count, StackUnwinder::BackendName());
    }
    out.append(line);

    for (size_t i = 0; i < count; ++i)
    {
        uintptr_t addr = reinterpret_cast<uintptr_t>(frames[i]);
        char sym_buf[320];
        SymbolResolver::FormatReadableSymbol(addr, resolved_frames[i], sym_buf, sizeof(sym_buf));
        snprintf(line, sizeof(line), "  #%02zu %s\n", i, sym_buf);
        out.append(line);
    }

#if defined(__linux__) || defined(__APPLE__)
    std::string cmd;
    bool has_main_addr = false;
    cmd.reserve(256);
#if defined(__APPLE__)
    snprintf(line, sizeof(line), "  atos -o %s", exe_name);
#else
    snprintf(line, sizeof(line), "  addr2line -f -C -p -e %s", exe_name);
#endif
    cmd.append(line);
    for (size_t i = 0; i < count; ++i)
    {
        if (resolved_frames[i].matched && resolved_frames[i].is_main)
        {
            snprintf(line, sizeof(line), " 0x%llx",
                     static_cast<unsigned long long>(resolved_frames[i].file_offset));
            cmd.append(line);
            has_main_addr = true;
        }
    }
    if (has_main_addr)
    {
        out.append(cmd);
    }
    else if (!out.empty() && out[out.size() - 1] == '\n')
    {
        out.erase(out.size() - 1);
    }
#else
    if (!out.empty() && out[out.size() - 1] == '\n')
    {
        out.erase(out.size() - 1);
    }
#endif
    return out;
}

#if defined(__linux__) || defined(__APPLE__)
void CrashHandler::SignalEntry(int sig, siginfo_t* info, void* context)
{
    Instance().HandleSignal(sig, info, context);
}

void CrashHandler::HandleSignal(int sig, siginfo_t* info, void* context)
{
    long tid = SafeGetTid();
    if (sig == SIGABRT && m_fatal_tid.load() == tid)
    {
        ::signal(sig, SIG_DFL);
        sigset_t unblock_set;
        sigemptyset(&unblock_set);
        sigaddset(&unblock_set, sig);
        ::sigprocmask(SIG_UNBLOCK, &unblock_set, NULL);
        ::raise(sig);
        ::_exit(128 + sig);
    }

    if (m_crash_entered.exchange(1) != 0)
    {
        // 若是另一个线程并发崩溃，短暂等待首个崩溃线程落盘与 fsync 完成，避免日志交错
        if (m_crash_tid.load() != tid)
        {
            struct timespec req;
            req.tv_sec = 0;
            req.tv_nsec = 10 * 1000 * 1000L; // 10ms
            for (int i = 0; i < 20; ++i)
            {
                ::nanosleep(&req, NULL);
            }
        }
        ::signal(sig, SIG_DFL);
        sigset_t unblock_set;
        sigemptyset(&unblock_set);
        sigaddset(&unblock_set, sig);
        ::sigprocmask(SIG_UNBLOCK, &unblock_set, NULL);
        ::raise(sig);
        ::_exit(128 + sig);
    }
    m_crash_tid.store(tid);

    ArchRegisters regs;
    StackUnwinder::ExtractRegisters(context, regs);

    void* frames[kMaxCrashFrames];
    size_t count = StackUnwinder::Capture(frames, kMaxCrashFrames, 0);

    // 仅在实际发生崩溃时再按需创建/轮转 crash.log（open/stat/rename 均异步信号安全）
    int crash_fd = -1;
    if (m_crash_path[0] != '\0')
    {
        struct stat st;
        if (m_crash_backup_path[0] != '\0' &&
            ::stat(m_crash_path, &st) == 0 &&
            st.st_size >= static_cast<off_t>(kDefaultMaxCrashFileBytes))
        {
            (void)::rename(m_crash_path, m_crash_backup_path);
        }
        crash_fd = ::open(m_crash_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    }

    {
        SafeWriter writer(crash_fd);
        writer.PutStr("\n==================== CRASH BACKTRACE ====================\n");

        writer.PutStr("Time     : ");
        writer.PutTimestamp(m_gmtoff_sec);
        writer.PutChar('\n');

        writer.PutStr("Process  : ");
        writer.PutStr(m_resolver.ExeName()[0] ? m_resolver.ExeName() : "unknown");
        writer.PutStr(" (pid=");
        writer.PutDec(static_cast<uint64>(::getpid()));
        writer.PutStr(", tid=");
        writer.PutDec(tid > 0 ? static_cast<uint64>(tid) : 0ULL);
        writer.PutStr(")\n");

        if (m_resolver.BuildId()[0] != '\0')
        {
            writer.PutStr("Build-ID : ");
            writer.PutStr(m_resolver.BuildId());
            writer.PutChar('\n');
        }

        writer.PutStr("Signal   : ");
        writer.PutDec(sig > 0 ? static_cast<uint64>(sig) : 0ULL);
        writer.PutStr(" (");
        writer.PutStr(SignalName(sig));
        writer.PutStr(") code=");
        int si_code = info ? info->si_code : 0;
        writer.PutSigned(si_code);
        writer.PutStr(" (");
        writer.PutStr(SignalCodeDesc(sig, si_code));
        writer.PutStr(") fault_addr=");
        uintptr_t fault_addr = info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0;
        writer.PutHex(fault_addr, sizeof(uintptr_t) * 2);
        writer.PutChar('\n');

        if (regs.has_pc || regs.has_lr || regs.has_sp || regs.has_fp)
        {
            writer.PutStr("Regs     :");
            if (regs.has_pc)
            {
                writer.PutStr(" pc=");
                writer.PutHex(regs.pc, sizeof(uintptr_t) * 2);
            }
            if (regs.has_lr)
            {
                writer.PutStr(" lr=");
                writer.PutHex(regs.lr, sizeof(uintptr_t) * 2);
            }
            if (regs.has_sp)
            {
                writer.PutStr(" sp=");
                writer.PutHex(regs.sp, sizeof(uintptr_t) * 2);
            }
            if (regs.has_fp)
            {
                writer.PutStr(" fp=");
                writer.PutHex(regs.fp, sizeof(uintptr_t) * 2);
            }
            writer.PutChar('\n');
        }

        writer.PutStr("---------------------------------------------------------\n");
        writer.PutStr("Stack Trace (");
        writer.PutDec(static_cast<uint64>(count));
        writer.PutStr(" frames, unwinder=");
        writer.PutStr(StackUnwinder::BackendName());
        writer.PutStr("):\n");

        for (size_t i = 0; i < count; ++i)
        {
            uintptr_t addr = reinterpret_cast<uintptr_t>(frames[i]);
            ResolvedFrame rf;
            m_resolver.Resolve(addr, rf);

            writer.PutStr("  #");
            writer.PutDecPad(static_cast<uint64>(i), 2);
            writer.PutChar(' ');
            writer.PutHex(addr, sizeof(uintptr_t) * 2);
            if (rf.matched)
            {
                writer.PutStr(" [");
                writer.PutStr(rf.module_name);
                writer.PutStr(" + ");
                writer.PutHex(rf.file_offset, 0);
                writer.PutChar(']');
            }
            else
            {
                writer.PutStr(" [<unknown>]");
            }
            writer.PutChar('\n');
        }

#if defined(__GLIBC__) || defined(__APPLE__)
        if (count > 0)
        {
            writer.PutStr("---------------------------------------------------------\n");
            writer.PutStr("Raw Symbols:\n");
            writer.Flush();
            ::backtrace_symbols_fd(frames, static_cast<int>(count), STDERR_FILENO);
            if (crash_fd >= 0 && crash_fd != STDERR_FILENO)
            {
                ::backtrace_symbols_fd(frames, static_cast<int>(count), crash_fd);
            }
        }
#endif

        writer.PutStr("---------------------------------------------------------\n");
#if defined(__APPLE__)
        writer.PutStr("Offline Resolve:\n  atos -o ");
#else
        writer.PutStr("Offline Resolve:\n  addr2line -f -C -p -e ");
#endif
        writer.PutStr(m_resolver.ExeName()[0] ? m_resolver.ExeName() : "app");

        uintptr_t main_offs[kMaxCrashFrames + 2];
        size_t main_off_count = 0;
        auto push_main_off = [&](uintptr_t off)
        {
            for (size_t k = 0; k < main_off_count; ++k)
            {
                if (main_offs[k] == off)
                {
                    return;
                }
            }
            if (main_off_count < sizeof(main_offs) / sizeof(main_offs[0]))
            {
                main_offs[main_off_count++] = off;
            }
        };

        if (regs.has_pc)
        {
            ResolvedFrame rf;
            if (m_resolver.Resolve(static_cast<uintptr_t>(regs.pc), rf) && rf.is_main)
            {
                push_main_off(rf.file_offset);
            }
        }
        if (regs.has_lr)
        {
            ResolvedFrame rf;
            if (m_resolver.Resolve(static_cast<uintptr_t>(regs.lr), rf) && rf.is_main)
            {
                push_main_off(rf.file_offset);
            }
        }
        for (size_t i = 0; i < count; ++i)
        {
            ResolvedFrame rf;
            if (m_resolver.Resolve(reinterpret_cast<uintptr_t>(frames[i]), rf) && rf.is_main)
            {
                push_main_off(rf.file_offset);
            }
        }
        if (main_off_count == 0)
        {
            writer.PutStr(" <no-main-text-frames>");
        }
        else
        {
            for (size_t i = 0; i < main_off_count; ++i)
            {
                writer.PutChar(' ');
                writer.PutHex(main_offs[i], 0);
            }
        }
        writer.PutChar('\n');

        bool has_shlib = false;
        for (size_t i = 0; i < count; ++i)
        {
            ResolvedFrame rf;
            if (m_resolver.Resolve(reinterpret_cast<uintptr_t>(frames[i]), rf) && !rf.is_main)
            {
                if (!has_shlib)
                {
                    writer.PutStr("  # Shared libs:");
                    has_shlib = true;
                }
                writer.PutStr(" [");
                writer.PutStr(rf.module_name);
                writer.PutChar(':');
                writer.PutHex(rf.file_offset, 0);
                writer.PutChar(']');
            }
        }
        if (has_shlib)
        {
            writer.PutChar('\n');
        }

        writer.PutStr("=========================================================\n");
        writer.Flush();
    }

    if (crash_fd >= 0)
    {
        ::fsync(crash_fd);
        ::close(crash_fd);
    }

    ::signal(sig, SIG_DFL);
    sigset_t unblock_set;
    sigemptyset(&unblock_set);
    sigaddset(&unblock_set, sig);
    ::sigprocmask(SIG_UNBLOCK, &unblock_set, NULL);
    ::raise(sig);
    ::_exit(128 + sig);
}
#elif defined(_WIN32)
LONG WINAPI CrashHandler::UnhandledExceptionEntry(EXCEPTION_POINTERS* ep)
{
    return Instance().HandleWindowsException(ep);
}

LONG CrashHandler::HandleWindowsException(EXCEPTION_POINTERS* ep)
{
    long tid = SafeGetTid();
    if (m_crash_entered.exchange(1) != 0)
    {
        if (m_crash_tid.load() != tid)
        {
            for (int i = 0; i < 20; ++i)
            {
                ::Sleep(10);
            }
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    m_crash_tid.store(tid);

    ArchRegisters regs;
    StackUnwinder::ExtractRegisters(ep ? ep->ContextRecord : NULL, regs);

    void* frames[kMaxCrashFrames];
    size_t count = StackUnwinder::Capture(frames, kMaxCrashFrames, 0);

    HANDLE crash_handle = INVALID_HANDLE_VALUE;
    if (m_crash_path[0] != '\0')
    {
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (m_crash_backup_path[0] != '\0' &&
            ::GetFileAttributesExA(m_crash_path, GetFileExInfoStandard, &fad) != 0)
        {
            ULARGE_INTEGER sz;
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;
            if (sz.QuadPart >= static_cast<ULONGLONG>(kDefaultMaxCrashFileBytes))
            {
                ::MoveFileExA(m_crash_path, m_crash_backup_path, MOVEFILE_REPLACE_EXISTING);
            }
        }
        crash_handle = ::CreateFileA(m_crash_path,
                                     FILE_APPEND_DATA,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     NULL,
                                     OPEN_ALWAYS,
                                     FILE_ATTRIBUTE_NORMAL,
                                     NULL);
    }

    {
        SafeWriter writer(crash_handle);
        writer.PutStr("\n==================== CRASH BACKTRACE ====================\n");

        writer.PutStr("Time     : ");
        writer.PutTimestamp(m_gmtoff_sec);
        writer.PutChar('\n');

        writer.PutStr("Process  : ");
        writer.PutStr(m_resolver.ExeName()[0] ? m_resolver.ExeName() : "unknown");
        writer.PutStr(" (pid=");
        writer.PutDec(static_cast<uint64>(::GetCurrentProcessId()));
        writer.PutStr(", tid=");
        writer.PutDec(tid > 0 ? static_cast<uint64>(tid) : 0ULL);
        writer.PutStr(")\n");

        DWORD exc_code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
        uintptr_t exc_addr = (ep && ep->ExceptionRecord)
                                 ? reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress)
                                 : 0;
        writer.PutStr("Exception: ");
        writer.PutHex(exc_code, 8);
        writer.PutStr(" (");
        writer.PutStr(WinExceptionName(exc_code));
        writer.PutStr(") addr=");
        writer.PutHex(exc_addr, sizeof(uintptr_t) * 2);
        writer.PutChar('\n');

        if (regs.has_pc || regs.has_lr || regs.has_sp || regs.has_fp)
        {
            writer.PutStr("Regs     :");
            if (regs.has_pc)
            {
                writer.PutStr(" pc=");
                writer.PutHex(regs.pc, sizeof(uintptr_t) * 2);
            }
            if (regs.has_lr)
            {
                writer.PutStr(" lr=");
                writer.PutHex(regs.lr, sizeof(uintptr_t) * 2);
            }
            if (regs.has_sp)
            {
                writer.PutStr(" sp=");
                writer.PutHex(regs.sp, sizeof(uintptr_t) * 2);
            }
            if (regs.has_fp)
            {
                writer.PutStr(" fp=");
                writer.PutHex(regs.fp, sizeof(uintptr_t) * 2);
            }
            writer.PutChar('\n');
        }

        writer.PutStr("---------------------------------------------------------\n");
        writer.PutStr("Stack Trace (");
        writer.PutDec(static_cast<uint64>(count));
        writer.PutStr(" frames, unwinder=");
        writer.PutStr(StackUnwinder::BackendName());
        writer.PutStr("):\n");

        for (size_t i = 0; i < count; ++i)
        {
            uintptr_t addr = reinterpret_cast<uintptr_t>(frames[i]);
            ResolvedFrame rf;
            m_resolver.Resolve(addr, rf);

            writer.PutStr("  #");
            writer.PutDecPad(static_cast<uint64>(i), 2);
            writer.PutChar(' ');
            writer.PutHex(addr, sizeof(uintptr_t) * 2);
            if (rf.matched)
            {
                writer.PutStr(" [");
                writer.PutStr(rf.module_name);
                writer.PutStr(" + ");
                writer.PutHex(rf.file_offset, 0);
                writer.PutChar(']');
            }
            else
            {
                writer.PutStr(" [<unknown>]");
            }
            writer.PutChar('\n');
        }

        writer.PutStr("=========================================================\n");
        writer.Flush();
    }

    if (crash_handle != INVALID_HANDLE_VALUE)
    {
        ::FlushFileBuffers(crash_handle);
        ::CloseHandle(crash_handle);
    }

    return m_old_filter ? m_old_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}
#endif

}
