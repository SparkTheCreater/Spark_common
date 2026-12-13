#if !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "internal/crash_handler.h"
#include "internal/stack_unwinder.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#if defined(__GLIBC__)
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

#if defined(__linux__)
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

// 使用编译期固定大小静态备用栈，兼容 glibc >= 2.34 中 SIGSTKSZ 不再是编译期常量的变化
#if defined(__GNUC__)
__attribute__((aligned(16)))
#endif
char g_alt_stack[64 * 1024];

long SafeGetTid()
{
#if defined(SYS_gettid)
    return ::syscall(SYS_gettid);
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

/**
 * 异步信号安全格式化写器：纯栈缓冲 + 整数/十六进制转换 + write(2) 系统调用。
 */
class SafeWriter
{
public:
    explicit SafeWriter(int file_fd)
        : m_file_fd(file_fd)
        , m_used(0)
    {
    }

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
        WriteAllFd(STDERR_FILENO, m_buf, m_used);
        if (m_file_fd >= 0 && m_file_fd != STDERR_FILENO)
        {
            WriteAllFd(m_file_fd, m_buf, m_used);
        }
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
        struct timespec ts;
        if (::clock_gettime(CLOCK_REALTIME, &ts) != 0)
        {
            PutStr("0000-00-00 00:00:00.000");
            return;
        }
        int64 local_sec = static_cast<int64>(ts.tv_sec) + gmtoff_sec;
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
        uint64 ms = static_cast<uint64>(ts.tv_nsec / 1000000L);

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
    int m_file_fd;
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
#if defined(__linux__)
    , m_has_alt_stack(false)
#endif
{
    m_crash_path[0] = '\0';
    m_crash_backup_path[0] = '\0';
#if defined(__linux__)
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
#if defined(__linux__)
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
        // 目录变化时先恢复信号处理器，再刷新路径与映射快照，避免与并发崩溃信号产生竞争
        UninstallLocked();
    }

#if defined(__linux__)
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
#if defined(__linux__)
    m_fatal_tid.store(SafeGetTid());
#endif
}

void CrashHandler::ClearFatalAbortThread()
{
#if defined(__linux__)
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

    std::string cmd;
    bool has_main_addr = false;
    cmd.reserve(256);
    snprintf(line, sizeof(line), "  addr2line -f -C -p -e %s", exe_name);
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
    return out;
}

#if defined(__linux__)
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

#if defined(__GLIBC__)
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
        writer.PutStr("Offline Resolve:\n  addr2line -f -C -p -e ");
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
#endif

}
