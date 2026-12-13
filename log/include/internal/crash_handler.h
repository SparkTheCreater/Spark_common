#ifndef COMM_LOG_CRASH_HANDLER_H
#define COMM_LOG_CRASH_HANDLER_H

#include "comm_types.h"
#include "internal/symbol_resolver.h"

#include <atomic>
#include <mutex>
#include <stddef.h>
#include <string>

#if defined(__linux__) || defined(__APPLE__)
#include <signal.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace comm_log
{

class CrashHandler
{
public:
    static const uint32 kDefaultMaxCrashFileBytes = 2U * 1024U * 1024U;
    static const size_t kMaxCrashFrames = 48;

    static CrashHandler& Instance();

    /**
     * 控制是否在日志初始化时自动安装崩溃捕获处理器（默认开启）。
     */
    void SetEnabled(bool enabled);
    bool IsEnabled() const;

    /**
     * 安装崩溃信号/异常处理器（预热 unwinder、快照模块映射、准备 crash.log 路径）。
     * 幂等操作；若目录变更会平滑切换。
     */
    void Install(const std::string& log_dir);

    /**
     * 卸载崩溃信号/异常处理器，恢复先前的处理器状态。
     */
    void Uninstall();

    bool IsInstalled() const;

    /**
     * 标记/清除当前线程正在执行 LOG_FATAL 主动中止，避免重复输出第二份崩溃栈。
     */
    void MarkFatalAbortThread();
    void ClearFatalAbortThread();

    /**
     * 非信号上下文下格式化当前线程的可读调用栈（用于 LOG_BACKTRACE 与 LOG_FATAL）。
     */
    std::string FormatCurrentBacktrace(const char* tag, size_t skip_frames);

private:
    CrashHandler();
    ~CrashHandler();
    CrashHandler(const CrashHandler&);
    CrashHandler& operator=(const CrashHandler&);

    void PrepareCrashPathsLocked(const std::string& log_dir);
    void UninstallLocked();

#if defined(__linux__) || defined(__APPLE__)
    static void SignalEntry(int sig, siginfo_t* info, void* context);
    void HandleSignal(int sig, siginfo_t* info, void* context);
#elif defined(_WIN32)
    static LONG WINAPI UnhandledExceptionEntry(EXCEPTION_POINTERS* ep);
    LONG HandleWindowsException(EXCEPTION_POINTERS* ep);
#endif

private:
    static const size_t kHandledSignalCount = 5;

    std::mutex m_mutex;
    std::atomic<bool> m_enabled;
    std::atomic<bool> m_installed;
    std::atomic<int> m_crash_entered;
    std::atomic<long> m_crash_tid;
    std::atomic<long> m_fatal_tid;
    int64 m_gmtoff_sec;
    bool m_resolver_ready;
    std::string m_log_dir;
    char m_crash_path[1024];
    char m_crash_backup_path[1024];
    SymbolResolver m_resolver;

#if defined(__linux__) || defined(__APPLE__)
    bool m_has_alt_stack;
    stack_t m_old_alt_stack;
    struct sigaction m_old_actions[kHandledSignalCount];
    bool m_old_action_valid[kHandledSignalCount];
#elif defined(_WIN32)
    LPTOP_LEVEL_EXCEPTION_FILTER m_old_filter;
#endif
};

}

#endif
