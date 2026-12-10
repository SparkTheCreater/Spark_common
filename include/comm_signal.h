#ifndef COMM_SIGNAL_H
#define COMM_SIGNAL_H

#include "comm_error.h"

namespace comm
{
typedef void (*ShutdownCallback)(int32 signal_number, void* user_data);

class Signal
{
public:
    static bool IgnoreSigPipe(ErrorCode* out_err = nullptr);

    // Only one registration is active at a time. Callbacks run on ordinary
    // threads and must return without throwing. On POSIX, notifications may
    // coalesce when the queue is full. On Windows, console controls map to
    // SIGINT (Ctrl+C), SIGBREAK (Ctrl+Break), or SIGTERM (close/shutdown).
    static bool InstallShutdownHandler(ShutdownCallback callback, void* user_data = nullptr,
                                       ErrorCode* out_err = nullptr);

    // An external caller waits for callbacks to finish. A callback can request
    // uninstallation itself without waiting for its own return.
    static void UninstallShutdownHandler();
    static bool ShutdownRequested();
    static int32 LastShutdownSignal();
    static void ResetShutdownFlag();
};
}

#endif
