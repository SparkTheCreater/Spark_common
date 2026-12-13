# Spark_common

[English](README.md) | 中文

Spark_common 是一套面向 Linux、Windows 和 macOS 的 C++11 基础组件。业务代码调用同一套接口，文件、网络和进程操作由构建时选中的平台后端完成。`comm` 只依赖 C++ 标准库和系统库。

旧的线程、锁、时间和 Socket 接口仍是 header-only。已有程序不需要为了这些接口链接 `libcomm`。文件系统、环境变量、DNS、Poll、动态库、子进程和信号接口编进 `comm` 静态库。日志仍单独构建。

## 功能

- 一套接口覆盖 Linux、Windows 和 macOS，构建时选择平台后端。
- 旧的线程、锁、时间和 Socket 接口保持 header-only，已有程序不需要链接 `libcomm`。
- 文件系统、环境变量、DNS、Poll、动态库、子进程和信号接口编进 `comm` 静态库。
- 异步日志单独构建为 `libcomm_log.a`。
- 支持 CMake 和 Make 构建、CTest 测试套件，可选 ASan/UBSan 或 TSan。

## 快速开始

项目需要 CMake 3.16 或更新版本，以及支持 C++11 的工具链。下面的命令使用 CMake 3.20 新增的 `ctest --test-dir`。Linux 和 macOS 可以用：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

使用 Visual Studio 生成器时，在装有 MSVC 的 Windows 环境运行：

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

只构建库时，在配置命令加 `-DCOMM_BUILD_TESTS=OFF`。Linux 和 macOS 也可以运行 `make`，产物为 `build/make/libcomm.a`。交叉编译前使用独立的构建目录，避免复用本机架构的目标文件：

```sh
make PLATFORM=rk3568 RK3568_TOOLCHAIN=/path/to/rk3568-toolchain BUILD_DIR=build/rk3568
```

## 接入业务

把此仓库放在应用目录下的 `Spark_common/`，然后在应用的 `CMakeLists.txt` 里写：

```cmake
cmake_minimum_required(VERSION 3.16)
project(example LANGUAGES C CXX)

set(COMM_BUILD_TESTS OFF CACHE BOOL "Build SparkCommon tests")
add_subdirectory(Spark_common)

add_executable(example main.cpp)
target_compile_features(example PRIVATE cxx_std_11)
target_link_libraries(example PRIVATE comm)
```

`main.cpp` 查询主机名。失败时打印 `comm::ErrorCode` 对应的错误文本：

```cpp
#include "comm_env.h"

#include <iostream>
#include <string>

int main()
{
    std::string hostname;
    comm::ErrorCode error;
    if (!comm::Env::HostName(hostname, &error))
    {
        std::cerr << comm::ErrorToString(error) << '\n';
        return 1;
    }

    std::cout << hostname << '\n';
    return 0;
}
```

只用旧的 header-only 接口时，可以直接包含相应头文件，不链接 `comm`。手动构建时按需链接系统库，例如 Windows Socket 的 `ws2_32`。Windows 上使用 `Socket` 时，在打开第一个 socket 前调用 `Socket::Init()`，关闭最后一个后调用 `Socket::Cleanup()`；Win64 上用 `Socket::CreateNative()` 和 `COMM_SOCK_T` 保存完整句柄。

## 组件

| 功能 | 入口头文件 | 链接 |
| --- | --- | --- |
| 锁、事件、信号量、线程与 TLS | [`comm_lock.h`](include/comm_lock.h)、[`comm_semaphore.h`](include/comm_semaphore.h)、[`comm_thread.h`](include/comm_thread.h) | Header-only |
| 时钟、计时、CPU 与内存采样 | [`comm_time.h`](include/comm_time.h)、[`comm_cpuInfo.h`](include/comm_cpuInfo.h) | Header-only |
| IPv4/IPv6 地址、Socket、Select | [`comm_addr.h`](include/comm_addr.h)、[`comm_socket.h`](include/comm_socket.h)、[`comm_select.h`](include/comm_select.h) | Header-only |
| Poll、DNS 与网卡枚举 | [`comm_poll.h`](include/comm_poll.h)、[`comm_netdb.h`](include/comm_netdb.h) | `comm`；字节序转换为 header-only |
| 路径、文件、环境变量与系统信息 | [`comm_fs.h`](include/comm_fs.h)、[`comm_env.h`](include/comm_env.h) | `comm` |
| 动态库、子进程与退出信号 | [`comm_dylib.h`](include/comm_dylib.h)、[`comm_process.h`](include/comm_process.h)、[`comm_signal.h`](include/comm_signal.h) | `comm` |
| 异步日志 | [`comm_log.h`](include/comm_log.h)、[日志文档](log/comm_log.md) | 在 Linux 上用 `make -C log` 单独构建 `libcomm_log.a`（支持 `LOG_BACKTRACE` 与 Linux 崩溃信号回溯；非 Linux Unix 为空桩） |

应用从 `include/` 取头文件。静态库的实现放在 `src/common/`、`src/posix/` 和各系统后端目录；`cmake/modules/` 选择当前平台要编译的文件。内置的 INI 解析器不编入 `comm`。

## 测试

`test_legacy_header_only` 验证旧接口不链接 `comm` 也能工作。在 Unix 平台上，`test_comm_log_compat` 单独编译日志库并验证写入和落盘。其他测试覆盖线程同步、回环网络、UTF-8 路径、动态库加载和子进程输出捕获。

Linux x86_64、Windows 11 x64（MSVC 19.29）和 macOS 12 x86_64（AppleClang 12）已通过原生测试，rk3568（ARM64）已完成交叉编译。交叉编译不等于在板上运行测试。支持 sanitizer 的工具链可在独立构建目录分别启用 `COMM_ENABLE_ASAN_UBSAN` 或 `COMM_ENABLE_TSAN`，两者不能同时开启。

## 许可证

本项目使用 [MIT](LICENSE) 许可证。随附的 `inih` 按 BSD-3-Clause 分发，见[第三方声明](THIRD_PARTY_NOTICES.md)。
