# Common 通用组件库

Common 是一套轻量级的跨平台基础组件库，为上层业务提供统一的系统抽象层。它屏蔽了 Windows、Linux、macOS 等平台的差异，让开发者可以用一致的接口进行网络编程、多线程开发和日志记录。

## 目录结构

```
common/
├── include/           # 头文件（Header-only 实现）
│   ├── common.h       # 统一入口，包含所有组件
│   ├── comm_types.h   # 基础类型定义
│   ├── comm_thread.h  # 线程管理
│   ├── comm_lock.h    # 锁与同步原语
│   ├── comm_semaphore.h # 信号量
│   ├── comm_socket.h  # Socket 网络编程
│   ├── comm_select.h  # I/O 多路复用
│   ├── comm_addr.h    # 网络地址处理
│   ├── comm_netdb.h   # 网络数据库与字节序
│   ├── comm_time.h    # 时间工具
│   └── comm_log.h     # 日志宏定义
└── log/               # 异步日志库（静态库）
    ├── include/       # 日志库头文件
    ├── src/           # 日志库源码
    └── libcomm_log.a  # 编译产物
```

## 基础组件

### 类型定义 (comm_types.h)

提供跨平台的基础类型别名，避免平台差异带来的类型长度问题：

```cpp
typedef int8_t    int8;
typedef uint8_t   uint8;
typedef int16_t   int16;
typedef uint16_t  uint16;
typedef int32_t   int32;
typedef uint32_t  uint32;
typedef int64_t   int64;
typedef uint64_t  uint64;

const int32 RET_OK = 0;
const int32 RET_ERROR = -1;
```

同时定义了统一的网络地址结构 `COMM_ADDR_T`，支持 IPv4 和 IPv6。

### 线程管理 (comm_thread.h)

`Thread` 类提供跨平台的线程操作：

```cpp
// 创建线程
COMM_THREAD_HANDLE handle = Thread::Create(thread_func, params);

// 等待线程结束
Thread::Wait(handle);

// 创建分离线程（无需 Wait）
Thread::CreateDetached(thread_func, params);

// 获取当前线程 ID
COMM_THREAD_HANDLE self = Thread::GetSelfId();
```

`ThreadTls` 类提供线程本地存储 (TLS) 支持：

```cpp
uint32 key = ThreadTls::Create();
ThreadTls::SetValue(key, my_data);
void* data = ThreadTls::GetValue(key);
ThreadTls::Destroy(key);
```

### 锁与同步 (comm_lock.h, comm_semaphore.h)

**RAII 风格的锁守卫**：

```cpp
std::mutex m_mutex;

void safe_operation() {
    LockGuard guard(m_mutex);  // 构造时加锁，析构时解锁
    // 临界区代码...
}  // 自动解锁，异常安全
```

**信号量**：

```cpp
Semaphore sem(0);  // 初始计数为 0

// 线程 A：等待信号（支持超时）
sem.Wait(1000);  // 等待 1 秒

// 线程 B：发送信号
sem.Post();
```

### 网络编程 (comm_socket.h, comm_select.h, comm_addr.h)

`Socket` 类封装了 Berkeley Socket API：

```cpp
// 创建 TCP socket
int32 sock = Socket::Create(AF_INET, SOCK_STREAM, 0);

// 带超时的连接
Socket::ConnectWithTimeout(sock, &addr, sizeof(addr), 5000);

// 发送完整数据（自动处理部分发送）
Socket::Sendn(sock, buffer, length, timeout_ms);

// 设置 socket 选项
Socket::SetNonBlock(sock, true);
Socket::SetNoDelay(sock, true);
Socket::SetReuseAddr(sock, true);

// 组播支持
Socket::JoinMultiCastGroup(sock, &local, &group);
```

`Select` 类处理 I/O 多路复用，自动处理 EINTR 中断：

```cpp
fd_set readfds;
FD_ZERO(&readfds);
FD_SET(sock, &readfds);

struct timeval tv = {1, 0};  // 1 秒超时
int ret = Select::SelectEx(sock + 1, &readfds, NULL, NULL, &tv);
```

`CommAddr` 类简化网络地址操作：

```cpp
COMM_ADDR_T addr;
CommAddr::MakeAddrByString(AF_INET, "192.168.1.100", 8080, &addr);

uint16 port = CommAddr::GetAddrPort(&addr);
const char* ip = CommAddr::GetAddrString(&addr);
```

### 时间工具 (comm_time.h)

```cpp
// 获取当前时间戳（微秒）
int64 us = Time::TimeNow();

// 获取单调递增的毫秒计数（适合计算时间差）
uint32 tick = Time::GetTimeTick();

// 休眠
Time::SleepMs(100);
```

## 日志组件

日志组件是一个独立的异步日志库，专为嵌入式和服务端场景设计。

### 特性

- **分级日志**：TRACE / DEBUG / INFO / WARN / ERROR / FATAL
- **异步写入**：业务线程只负责入队，后台线程负责落盘
- **自动管理**：按天滚动文件、容量限制、过期清理
- **双通道输出**：控制台和文件可独立设置日志级别
- **异常保护**：FATAL 级别同步落盘后调用 `abort()`

### 使用方法

**初始化**：

```cpp
#include "comm_log.h"

CommLogConfig cfg;
cfg.log_dir = "/var/log/myapp";
cfg.max_total_bytes = 100 * 1024 * 1024;  // 100MB 总容量
cfg.keep_days = 30;                        // 保留 30 天
cfg.queue_capacity = 4096;                 // 队列容量
cfg.flush_interval_ms = 1000;              // 1 秒落盘一次
cfg.level = LOG_LEVEL_INFO;

comm_log_init(&cfg);
```

**记录日志**：

```cpp
LOG_TRACE("detailed trace info");
LOG_DEBUG("debug message: %d", value);
LOG_INFO("session started, id=%s", session_id);
LOG_WARN("buffer usage high: %d%%", percent);
LOG_ERROR("connection failed: %s", strerror(errno));

// 致命错误：同步落盘后终止进程
LOG_FATAL("unrecoverable error: %d", err);
```

**动态调整级别**：

```cpp
LOG_SetLevel(LOG_LEVEL_DEBUG);           // 全局级别
LOG_SetConsoleLevel(LOG_LEVEL_WARN);     // 控制台只显示 WARN 及以上
LOG_SetFileLevel(LOG_LEVEL_DEBUG);       // 文件记录 DEBUG 及以上
```

### 日志格式

```
[2026-01-30 14:23:45][INFO][rtsp_session.cpp:234] session started, id=abc123
```

### 文件管理

- 日志按天存储：`YYYY-MM-DD.log`
- 超过容量限制时，优先删除最旧的文件
- 超过保留天数的文件自动清理

## 平台兼容性

| 平台 | 状态 | 说明 |
|------|------|------|
| Linux (x86_64, ARM) | ✅ 完整支持 | 主要开发平台 |
| Windows | ✅ 完整支持 | 需链接 ws2_32.lib |
| macOS | ⚠️ 部分支持 | 信号量待完善 |
| Android | ✅ 支持 | 与 Linux 共用实现 |

## 快速开始

只需包含统一入口头文件：

```cpp
#include "common.h"

int main() {
    // 初始化 Socket（Windows 需要）
    Socket::Init();
    
    // 初始化日志
    CommLogConfig cfg = {"/tmp/log", 10*1024*1024, 7, 1024, 1000, 
                         LOG_LEVEL_INFO, LOG_LEVEL_INFO, LOG_LEVEL_INFO};
    comm_log_init(&cfg);
    
    LOG_INFO("application started");
    
    // 业务代码...
    
    Socket::Cleanup();
    return 0;
}
```

## 编译链接

```makefile
# 头文件路径
CFLAGS += -I$(COMMON_DIR)/include -I$(COMMON_DIR)/log/include

# 链接日志库
LDFLAGS += -L$(COMMON_DIR)/log -lcomm_log -lpthread
```
