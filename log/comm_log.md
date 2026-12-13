# 须知
此日志组件为发布设备运维设计，提供独立的异步落盘与空间管理能力。业务代码只需使用 `LOG_INFO/LOG_ERROR` 等宏即可，建议在程序启动早期完成初始化。

# 简介
这是一个面向嵌入式发布场景的轻量级日志组件。它提供 C 风格接口与静态库部署方式，支持异步写入、单目录按天文件管理、容量优先清理与按天保留策略。组件内部使用门面与策略等模式，保证结构清晰、可复用、易扩展。

## 核心功能
- 分级日志：TRACE/DEBUG/INFO/WARN/ERROR/FATAL
- 异步写入：阻塞队列保障不丢日志
- 单目录按天文件：`YYYY-MM-DD.log`
- 空间管理：容量优先清理，按天数补充清理
- FATAL 保护：同步落盘并附加当前线程调用栈后触发 `abort`
- 主动栈回溯：`LOG_BACKTRACE(tag)` / `comm_log_dump_backtrace` 采集并输出当前线程调用栈（WARN 级别，未初始化时输出到 `stderr`）
- 异常崩溃捕获（Linux / macOS / Windows）：初始化时自动安装信号或未处理异常处理器（`crash.log` 落盘与 `2MB` 轮转，Linux/macOS 支持 `sigaltstack` 与 `addr2line`/`atos` 提示，Windows 使用 `SetUnhandledExceptionFilter` + `DbgHelp`），可通过 `comm_log_set_crash_handler_enabled(0)` 关闭
- C 接口与宏兼容：`comm_log_api.h` + `comm_log.h`

## 架构介绍
组件划分为 API 层、调度层、输出层与策略层，职责清晰。
- 对外接口层（C API）：`comm_log_init/comm_log_write/comm_log_fatal`
- 门面层（Facade）：统一管理初始化、后台线程与清理流程
- 调度层（Dispatcher）：阻塞队列 + 条件变量，实现异步写入
- 输出层（FileSink）：只负责写入与切换文件
- 策略层（RetentionPolicy/Formatter）：清理与格式化可替换

## 类关系
```plantuml
@startuml
!option handwritten true

class CommLogAPI {
  +comm_log_init()
  +comm_log_write()
  +comm_log_fatal()
}

class LoggerFacade <<Facade>> {
  +Init()
  +Write()
  +FatalAndAbort()
}

class AsyncDispatcher
class FileSink
class RetentionPolicy <<Strategy>>
class TextFormatter <<Strategy>>

CommLogAPI --> LoggerFacade
LoggerFacade --> AsyncDispatcher
LoggerFacade --> FileSink
LoggerFacade --> RetentionPolicy
LoggerFacade --> TextFormatter
@enduml
```

## 运行流程图
```plantuml
@startuml
!option handwritten true

actor "业务线程" as App
participant "C API\n(comm_log_api)" as API
participant "门面\n(LoggerFacade)" as Facade
participant "控制台输出\n(Console)" as Console
participant "队列\n(AsyncDispatcher)" as Queue
participant "后台线程\n(LoggerThread)" as Worker
participant "文件输出\n(FileSink)" as Sink
participant "清理策略\n(RetentionPolicy)" as Policy

== 初始化 ==
App -> API: comm_log_init(config)
API -> Facade: Init(config)
Facade -> Facade: EnsureDir(0777)
Facade -> Facade: SetConsoleLevel/SetFileLevel
Facade -> Facade: StartQueue(capacity)
Facade -> Worker: CreateThread
Facade -> Policy: Cleanup(dir)

== 写入路径 ==
App -> API: LOG_INFO/LOG_ERROR
API -> Facade: Write(level, file, line, msg)
Facade -> Facade: 生成 LogRecord
alt level >= console_level
    Facade -> Console: 彩色打印(同步)
end
alt level >= file_level
    Facade -> Queue: Push(LogRecord) (阻塞队列)
    Queue --> Facade: OK
end

== 异步写入 ==
Worker -> Queue: Pop()
Queue --> Worker: LogRecord
Worker -> Facade: EnsureOpenForDate(date)
Worker -> Sink: WriteLine()
Worker -> Sink: Flush(队列写空或到间隔)
Worker -> Policy: Cleanup(跨天或定期)

@enduml
```

## 运行说明
- 初始化完成后创建后台写入线程，业务线程仅负责组包并入队。
- 队列满时阻塞等待，保证日志不丢失。
- 后台线程持续消费队列，按日期切换文件并写入。队列写空时立即落盘，日志稀疏时每条都及时进文件；一直有日志进来时按 `flush_interval_ms` 攒一批再落盘。
- 清理策略在初始化、跨天切换、定期触发时执行，优先按容量删除最老文件，再按天数删除。

# demo示例流程
1. 初始化日志
```
CommLogConfig cfg;
cfg.log_dir = "/home/log";
cfg.max_total_bytes = 100ULL * 1024ULL * 1024ULL;
cfg.keep_days = 30;
cfg.queue_capacity = 4096;
cfg.flush_interval_ms = 1000;
cfg.level = LOG_LEVEL_INFO;
comm_log_init(&cfg);
```

2. 业务日志调用
```
LOG_INFO("session start");
LOG_WARN("buffer low");
LOG_ERROR("connect failed");
```

3. 异常终止场景
适用场景：系统进入不可恢复状态（关键资源损坏、数据结构异常、内存越界等），需要保留最后一条日志并强制退出，便于定位问题。
不适合用于普通错误处理；普通错误应使用 LOG_ERROR/LOG_WARN。
```
LOG_FATAL("fatal error: %d", err);
```

4. 主动栈回溯与崩溃捕获控制
```
LOG_BACKTRACE("watchdog-timeout");
// 如业务方或测试框架自行接管崩溃信号，可关闭内置信号捕获：
comm_log_set_crash_handler_enabled(0);
```