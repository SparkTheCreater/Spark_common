list(APPEND COMM_POSIX_SOURCES src/posix/comm_poll_posix.cpp)
# The POSIX source also defines the platform-neutral Poller methods.
list(APPEND COMM_WIN_SOURCES src/posix/comm_poll_posix.cpp src/win/comm_poll_win.cpp)

list(APPEND COMM_COMMON_SOURCES src/common/comm_netdb_common.cpp)
list(APPEND COMM_POSIX_SOURCES src/posix/comm_netdb_posix.cpp)
list(APPEND COMM_LINUX_SOURCES src/linux/comm_netdb_linux.cpp)
list(APPEND COMM_MACOS_SOURCES src/macos/comm_netdb_macos.cpp)
list(APPEND COMM_WIN_SOURCES src/win/comm_netdb_win.cpp)
