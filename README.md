# Spark_common

English | [中文](README.zh.md)

Spark_common is a C++11 library for Linux, Windows, and macOS. Application code calls the same interfaces; the build selects the backend for file, network, and process operations. `comm` depends only on the C++ standard library and system libraries.

The existing thread, lock, time, and socket APIs remain header-only. An application that already uses them does not need to link `libcomm`. File system, environment, DNS, poll, dynamic library, process, and signal APIs are built into the `comm` static library. Logging still builds separately.

## Features

- One interface for Linux, Windows, and macOS; the build selects the platform backend.
- The existing thread, lock, time, and socket APIs stay header-only, so an application that already uses them does not link `libcomm`.
- File system, environment, DNS, poll, dynamic library, process, and signal APIs are built into the `comm` static library.
- Asynchronous logging is built separately as `libcomm_log.a`.
- CMake and Make builds, a CTest suite, and optional ASan/UBSan or TSan configurations.

## Quick start

The project requires CMake 3.16 or later and a toolchain with C++11 support. The commands below use CMake 3.20 or later for `ctest --test-dir`. On Linux and macOS:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows with MSVC and a Visual Studio generator:

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

To build just the library, configure with `-DCOMM_BUILD_TESTS=OFF`. On Linux and macOS, `make` also builds `build/make/libcomm.a`. Use a separate build directory when cross-compiling so Make does not reuse host object files:

```sh
make PLATFORM=rk3568 RK3568_TOOLCHAIN=/path/to/rk3568-toolchain BUILD_DIR=build/rk3568
```

## Use it in an application

Put this repository in a `Spark_common/` subdirectory of the application. In the application's `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(example LANGUAGES C CXX)

set(COMM_BUILD_TESTS OFF CACHE BOOL "Build SparkCommon tests")
add_subdirectory(Spark_common)

add_executable(example main.cpp)
target_compile_features(example PRIVATE cxx_std_11)
target_link_libraries(example PRIVATE comm)
```

This `main.cpp` prints the host name. On failure it prints the message for the returned `comm::ErrorCode`:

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

If you only use the header-only APIs, include their headers without linking `comm`. When building by hand, link the system libraries your code needs, such as `ws2_32` for Windows sockets. On Windows, call `Socket::Init()` before opening the first socket and `Socket::Cleanup()` after closing the last one. On Win64, use `Socket::CreateNative()` and `COMM_SOCK_T` to keep the full socket handle.

## Components

| What it does | Headers | Link |
| --- | --- | --- |
| Locks, events, semaphores, threads, and TLS | [`comm_lock.h`](include/comm_lock.h), [`comm_semaphore.h`](include/comm_semaphore.h), [`comm_thread.h`](include/comm_thread.h) | Header-only |
| Clocks, timing, CPU and memory sampling | [`comm_time.h`](include/comm_time.h), [`comm_cpuInfo.h`](include/comm_cpuInfo.h) | Header-only |
| IPv4/IPv6 addresses, sockets, and select | [`comm_addr.h`](include/comm_addr.h), [`comm_socket.h`](include/comm_socket.h), [`comm_select.h`](include/comm_select.h) | Header-only |
| Poll, DNS, and network interface enumeration | [`comm_poll.h`](include/comm_poll.h), [`comm_netdb.h`](include/comm_netdb.h) | `comm`; byte-order helpers are header-only |
| Paths, files, environment, and system information | [`comm_fs.h`](include/comm_fs.h), [`comm_env.h`](include/comm_env.h) | `comm` |
| Dynamic libraries, child processes, and shutdown signals | [`comm_dylib.h`](include/comm_dylib.h), [`comm_process.h`](include/comm_process.h), [`comm_signal.h`](include/comm_signal.h) | `comm` |
| Asynchronous logging | [`comm_log.h`](include/comm_log.h), [log documentation](log/comm_log.md) | Build `libcomm_log.a` separately with `make -C log` on Linux (includes `LOG_BACKTRACE` and Linux crash-signal backtrace capture; stubbed on non-Linux Unix) |

Applications include headers from `include/`. The static library gets its implementation from `src/common/`, `src/posix/`, and the OS backend directories. The fragments in `cmake/modules/` select the files for the target platform. The bundled INI parser is not part of `comm`.

## Tests

`test_legacy_header_only` verifies that the legacy APIs work without linking `comm`. On Unix, `test_comm_log_compat` builds the separate logging library and exercises file output. The other tests cover thread synchronization, loopback networking, UTF-8 paths, dynamic library loading, and child process output capture.

Linux x86_64, Windows 11 x64 (MSVC 19.29), and macOS 12 x86_64 (AppleClang 12) have been tested natively. rk3568 (ARM64) has been cross-compiled. The cross-build does not run tests on the board. With a toolchain that supports sanitizers, configure separate build directories with `COMM_ENABLE_ASAN_UBSAN` or `COMM_ENABLE_TSAN`; the two options cannot be enabled together.

## License

Released under the [MIT](LICENSE) license. The bundled `inih` parser is distributed under BSD-3-Clause; see [third-party notices](THIRD_PARTY_NOTICES.md).
