#include "internal/logger_facade.h"
#include "internal/crash_handler.h"
#include "internal/fs_util.h"
#include "internal/stack_unwinder.h"
#include "internal/time_util.h"

#include "comm_thread.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif
#include <stdint.h>
#include <vector>

namespace comm_log
{

static void (*g_fatal_abort)() = abort;

void SetFatalAbortHook(void (*fn)())
{
    g_fatal_abort = fn ? fn : abort;
}

static bool IsValidLevel(LogLevel level)
{
    return level >= LOG_LEVEL_TRACE && level <= LOG_LEVEL_NONE;
}

static bool FormatMessage(const char* format, va_list args, std::string& message)
{
    if (!format)
    {
        message.clear();
        return true;
    }
    va_list measure_args;
    va_copy(measure_args, args);
    int length = vsnprintf(NULL, 0, format, measure_args);
    va_end(measure_args);
    if (length < 0)
    {
        return false;
    }
    std::vector<char> buffer((size_t)length + 1);
    int written = vsnprintf(buffer.data(), buffer.size(), format, args);
    if (written != length)
    {
        return false;
    }
    message.assign(buffer.data(), (size_t)length);
    return true;
}

void* CALLBACK LoggerThread(void* arg)
{
    LoggerFacade* self = (LoggerFacade*)arg;
    self->Run();
    return NULL;
}

LoggerFacade& LoggerFacade::Instance()
{
    static LoggerFacade inst;
    return inst;
}

LoggerFacade::LoggerFacade()
    : m_running(false)
    , m_level(LOG_LEVEL_INFO)
    , m_console_level(LOG_LEVEL_INFO)
    , m_file_level(LOG_LEVEL_INFO)
    , m_thread(COMM_INVALID_THREAD)
    , m_last_flush_ms(0)
    , m_next_cleanup_ms(0)
    , m_next_part(0)
    , m_last_io_error(0)
    , m_last_error_report_ms(0)
{
    memset(&m_config, 0, sizeof(m_config));
    // 确保 CrashHandler 在 LoggerFacade 之前构造，防止进程退出时静态析构逆序问题
    (void)CrashHandler::Instance();
}

LoggerFacade::~LoggerFacade()
{
    Fini();
}

int32 LoggerFacade::Init(const CommLogConfig& config)
{
    std::lock_guard<std::mutex> guard(m_state_mutex);
    if (m_running.load())
    {
        return RET_ERROR;
    }
    if (!config.log_dir || config.log_dir[0] == 0)
    {
        return RET_ERROR;
    }
    if (!IsValidLevel(config.level) ||
        !IsValidLevel(config.console_level) ||
        !IsValidLevel(config.file_level) ||
        config.queue_capacity == 0)
    {
        return RET_ERROR;
    }

    CommLogConfig saved_config = m_config;
    std::string saved_dir = m_log_dir;
    LogLevel saved_level = m_level.load();
    LogLevel saved_console = m_console_level.load();
    LogLevel saved_file = m_file_level.load();
    uint64 saved_max_bytes = 0;
    uint32 saved_keep_days = 0;

    m_config = config;
    m_level.store(config.level);
    m_console_level.store(config.console_level);
    m_file_level.store(config.file_level);
    m_log_dir = config.log_dir;

    if (!FsUtil::EnsureDir(m_log_dir, 0777))
    {
        m_config = saved_config;
        m_log_dir = saved_dir;
        m_level.store(saved_level);
        m_console_level.store(saved_console);
        m_file_level.store(saved_file);
        m_running.store(false);
        return RET_ERROR;
    }

    m_retention.Configure(config.max_total_bytes, config.keep_days);
    m_next_part = 0;
    m_active_date_key.clear();

    uint64 now = TimeUtil::NowMs();
    TimeInfo t = TimeUtil::ToLocalTime(now);
    std::string date_key = TimeUtil::DateKey(t);
    m_retention.SetCurrentDateKey(date_key);
    m_last_flush_ms = now;
    m_next_cleanup_ms = config.cleanup_interval_ms > 0
                            ? now + config.cleanup_interval_ms
                            : 0;

    if (!TryCleanup(date_key))
    {
        m_config = saved_config;
        m_log_dir = saved_dir;
        m_level.store(saved_level);
        m_console_level.store(saved_console);
        m_file_level.store(saved_file);
        m_retention.Configure(saved_max_bytes, saved_keep_days);
        return RET_ERROR;
    }

    m_dispatcher.Start(config.queue_capacity);
    m_running.store(true);

    m_thread = Thread::Create(LoggerThread, this, 0, false, 0, 0);
    if (m_thread == COMM_INVALID_THREAD)
    {
        m_running.store(false);
        m_dispatcher.Stop();
        m_dispatcher.NotifyAll();
        m_config = saved_config;
        m_log_dir = saved_dir;
        m_level.store(saved_level);
        m_console_level.store(saved_console);
        m_file_level.store(saved_file);
        m_retention.Configure(saved_max_bytes, saved_keep_days);
        return RET_ERROR;
    }
    if (CrashHandler::Instance().IsEnabled())
    {
        CrashHandler::Instance().Install(m_log_dir);
    }
    return RET_OK;
}

void LoggerFacade::Fini()
{
    std::lock_guard<std::mutex> guard(m_state_mutex);
    if (!m_running.load() && m_thread == COMM_INVALID_THREAD)
    {
        return;
    }
    m_running.store(false);
    m_dispatcher.Stop();
    m_dispatcher.NotifyAll();

    if (m_thread != COMM_INVALID_THREAD)
    {
        Thread::Wait(m_thread);
        m_thread = COMM_INVALID_THREAD;
    }

    if (!m_sink.FlushSync())
    {
        ReportIoError(errno);
    }
    if (!m_sink.Close())
    {
        ReportIoError(errno);
    }
    m_dispatcher.Complete(m_dispatcher.LastSequence());
    CrashHandler::Instance().Uninstall();
}

void LoggerFacade::SetLevel(LogLevel level)
{
    m_level.store(level);
    m_console_level.store(level);
    m_file_level.store(level);
}

LogLevel LoggerFacade::GetLevel() const
{
    return m_level.load();
}

void LoggerFacade::SetConsoleLevel(LogLevel level)
{
    m_console_level.store(level);
}

LogLevel LoggerFacade::GetConsoleLevel() const
{
    return m_console_level.load();
}

void LoggerFacade::SetFileLevel(LogLevel level)
{
    m_file_level.store(level);
}

LogLevel LoggerFacade::GetFileLevel() const
{
    return m_file_level.load();
}

void LoggerFacade::SetCrashHandlerEnabled(bool enabled)
{
    std::lock_guard<std::mutex> guard(m_state_mutex);
    CrashHandler::Instance().SetEnabled(enabled);
    if (!m_running.load())
    {
        return;
    }
    if (enabled)
    {
        CrashHandler::Instance().Install(m_log_dir);
    }
    else
    {
        CrashHandler::Instance().Uninstall();
    }
}

void LoggerFacade::Write(LogLevel level,
                         const char* file,
                         const char* func,
                         int line,
                         const char* format,
                         va_list args)
{
    if (!m_running.load())
    {
        return;
    }
    if (!format || !IsValidLevel(level) || level == LOG_LEVEL_NONE || level < m_level.load())
    {
        return;
    }

    std::string message;
    if (!FormatMessage(format, args, message))
    {
        return;
    }

    DispatchRecord(level, file, func, line, message);
}

COMM_LOG_NOINLINE
void LoggerFacade::DumpBacktrace(const char* file,
                                 const char* func,
                                 int line,
                                 const char* tag)
{
    std::string bt = CrashHandler::Instance().FormatCurrentBacktrace(tag, 2);
    COMM_LOG_PREVENT_TAIL_CALL();
    if (!m_running.load())
    {
        std::lock_guard<std::mutex> guard(m_console_mutex);
        fprintf(stderr, "%s\n", bt.c_str());
        fflush(stderr);
        return;
    }
    DispatchRecord(LOG_LEVEL_WARN, file, func, line, bt);
}

COMM_LOG_NOINLINE
void LoggerFacade::FatalAndAbort(const char* file,
                                 const char* func,
                                 int line,
                                 const char* format,
                                 va_list args)
{
    std::string message;
    if (!FormatMessage(format, args, message))
    {
        message = "failed to format fatal log";
    }
    std::string bt = CrashHandler::Instance().FormatCurrentBacktrace("LOG_FATAL", 2);
    COMM_LOG_PREVENT_TAIL_CALL();
    if (!bt.empty())
    {
        message.push_back('\n');
        message.append(bt);
    }

    LogRecord record;
    record.level = LOG_LEVEL_FATAL;
    record.timestamp_ms = TimeUtil::NowMs();
    record.line = line;
    record.file = file ? file : "";
    record.func = func ? func : "";
    record.message = message;
    record.date_key = TimeUtil::DateKey(TimeUtil::ToLocalTime(record.timestamp_ms));

    if (LOG_LEVEL_FATAL >= m_console_level.load())
    {
        WriteConsole(record);
    }

    if (m_running.exchange(false))
    {
        m_dispatcher.Push(record, record.sequence);
        m_dispatcher.Stop();
        Flush();
    }
    CrashHandler::Instance().MarkFatalAbortThread();
    g_fatal_abort();
    CrashHandler::Instance().ClearFatalAbortThread();
}

int32 LoggerFacade::LastIoError() const
{
    return m_last_io_error.load();
}

void LoggerFacade::Flush()
{
    uint64 target = m_dispatcher.LastSequence();
    if (!m_running.load() && target == 0)
    {
        return;
    }
    m_dispatcher.Wait(target);
    std::lock_guard<std::mutex> guard(m_sink_mutex);
    if (!m_sink.FlushSync())
    {
        ReportIoError(errno);
    }
}

void LoggerFacade::Run()
{
    for (;;)
    {
        uint32 timeout_ms = 0;
        if (m_next_cleanup_ms != 0)
        {
            uint64 now = TimeUtil::NowMs();
            uint64 wait_ms = m_next_cleanup_ms > now ? m_next_cleanup_ms - now : 1;
            timeout_ms = wait_ms > UINT32_MAX ? UINT32_MAX : (uint32)wait_ms;
        }
        LogRecord record;
        if (!m_dispatcher.Pop(record, timeout_ms))
        {
            if (!m_running.load())
            {
                break;
            }
            uint64 now = TimeUtil::NowMs();
            if (m_next_cleanup_ms != 0 && now >= m_next_cleanup_ms)
            {
                std::lock_guard<std::mutex> guard(m_sink_mutex);
                if (!TryCleanup(TimeUtil::DateKey(TimeUtil::ToLocalTime(now)), m_sink.CurrentPath()))
                {
                    ReportIoError(errno);
                }
                m_next_cleanup_ms = now + m_config.cleanup_interval_ms;
            }
            continue;
        }

        {
            std::lock_guard<std::mutex> guard(m_sink_mutex);
            if (!EnsureOpenForDate(record.date_key))
            {
                ReportIoError(errno);
            }
            else if (!WriteRecord(record))
            {
                ReportIoError(errno);
            }
            if (m_sink.IsOpen())
            {
                uint64 now = TimeUtil::NowMs();
                if (m_dispatcher.Size() == 0 ||
                    (m_config.flush_interval_ms > 0 && now - m_last_flush_ms >= m_config.flush_interval_ms))
                {
                    if (!m_sink.Flush())
                    {
                        ReportIoError(errno);
                    }
                    m_last_flush_ms = now;
                }
            }
        }
        m_dispatcher.Complete(record.sequence);
    }
}

bool LoggerFacade::EnsureOpenForDate(const std::string& date_key)
{
    if (m_active_date_key != date_key)
    {
        m_next_part = 0;
    }
    if (m_sink.IsOpen() && m_sink.CurrentDateKey() == date_key)
    {
        return true;
    }
    std::string path = m_log_dir + "/" + date_key;
    if (m_next_part == 0)
    {
        FileCatalog catalog;
        if (!catalog.Scan(m_log_dir))
        {
            return false;
        }
        const std::vector<LogFileInfo>& files = catalog.Files();
        const LogFileInfo* latest = NULL;
        uint32 highest = 0;
        for (size_t i = 0; i < files.size(); ++i)
        {
            if (files[i].date_key != date_key)
            {
                continue;
            }
            latest = &files[i];
            std::string name = files[i].path.substr(m_log_dir.size() + 1);
            if (name.size() > 14)
            {
                uint32 part = 0;
                if (FileCatalog::PartNumber(name, part))
                {
                    highest = part > highest ? part : highest;
                }
            }
        }
        if (latest)
        {
            std::string name = latest->path.substr(m_log_dir.size() + 1);
            if (name.size() > 14 && !FileCatalog::PartNumber(name, m_next_part))
            {
                return false;
            }
            uint64 part_size = m_config.max_total_bytes > 0 ? m_config.max_total_bytes / 10 : 0;
            if (part_size > 0 && latest->size >= part_size)
            {
                if (highest == UINT32_MAX)
                {
                    errno = EFBIG;
                    return false;
                }
                m_next_part = highest + 1;
            }
        }
    }
    if (m_next_part == 0)
    {
        path += ".log";
    }
    else
    {
        char suffix[32];
        snprintf(suffix, sizeof(suffix), ".%03u.log", m_next_part);
        path += suffix;
    }
    if (!m_sink.OpenPath(path, date_key))
    {
        return false;
    }
    m_active_date_key = date_key;
    return TryCleanup(date_key, m_sink.CurrentPath());
}

bool LoggerFacade::WriteRecord(const LogRecord& record)
{
    std::string line = m_formatter.Format(record);
    if (!m_sink.WriteLine(line))
    {
        return false;
    }
    uint64 part_size = m_config.max_total_bytes > 0 ? m_config.max_total_bytes / 10 : 0;
    if (part_size > 0 && m_sink.CurrentSize() >= part_size)
    {
        if (m_next_part == UINT32_MAX)
        {
            errno = EFBIG;
            return false;
        }
        ++m_next_part;
        if (!m_sink.Close())
        {
            return false;
        }
    }
    return true;
}

bool LoggerFacade::TryCleanup(const std::string& date_key, const std::string& active_path)
{
    m_retention.SetCurrentDateKey(date_key);
    return m_retention.Cleanup(m_log_dir, active_path);
}

void LoggerFacade::DispatchRecord(LogLevel level,
                                  const char* file,
                                  const char* func,
                                  int line,
                                  const std::string& message)
{
    LogRecord record;
    record.level = level;
    record.timestamp_ms = TimeUtil::NowMs();
    record.line = line;
    record.file = file ? file : "";
    record.func = func ? func : "";
    record.message = message;
    record.date_key = TimeUtil::DateKey(TimeUtil::ToLocalTime(record.timestamp_ms));

    LogLevel console_level = m_console_level.load();
    LogLevel file_level = m_file_level.load();
    if (console_level == LOG_LEVEL_NONE && file_level == LOG_LEVEL_NONE)
    {
        return;
    }

    if (level >= console_level)
    {
        WriteConsole(record);
    }
    if (level >= file_level)
    {
        EnqueueRecord(record);
    }
}

void LoggerFacade::EnqueueRecord(LogRecord& record)
{
    m_dispatcher.Push(record, record.sequence);
}

void LoggerFacade::ReportIoError(int error)
{
    if (error == 0)
    {
        error = EIO;
    }
    m_last_io_error.store(error);
    uint64 now = TimeUtil::NowMs();
    uint64 previous = m_last_error_report_ms.load();
    if (previous != 0 && now - previous < 1000)
    {
        return;
    }
    m_last_error_report_ms.store(now);
    fprintf(stderr, "comm-log: file I/O error: %s (errno=%d)\n", strerror(error), error);
    fflush(stderr);
}

void LoggerFacade::WriteConsole(const LogRecord& record)
{
    const char* color = "\033[0m";
    const char* level_str = "INFO";
    switch (record.level)
    {
        case LOG_LEVEL_TRACE:
            color = "\033[35m";
            level_str = "TRAC";
            break;
        case LOG_LEVEL_DEBUG:
            color = "\033[32m";
            level_str = "DEBG";
            break;
        case LOG_LEVEL_INFO:
            color = "\033[34m";
            level_str = "INFO";
            break;
        case LOG_LEVEL_WARN:
            color = "\033[33m";
            level_str = "WARN";
            break;
        case LOG_LEVEL_ERROR:
            color = "\033[31m";
            level_str = "ERRO";
            break;
        case LOG_LEVEL_FATAL:
            color = "\033[31m";
            level_str = "FATL";
            break;
        default:
            break;
    }

    TimeInfo t = TimeUtil::ToLocalTime(record.timestamp_ms);
    std::string time_str = TimeUtil::TimeString(t);

    FILE* stream = (record.level >= LOG_LEVEL_ERROR) ? stderr : stdout;
    std::lock_guard<std::mutex> guard(m_console_mutex);
    fprintf(stream, "%s[%s][%s][%s:%d] %s\033[0m\n",
            color,
            time_str.c_str(),
            level_str,
            record.file.c_str(),
            record.line,
            record.message.c_str());
    fflush(stream);
}

}
