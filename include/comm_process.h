#ifndef COMM_PROCESS_H
#define COMM_PROCESS_H

#include "comm_error.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace comm
{
struct ProcessOptions
{
    std::string working_dir;
    std::vector<std::pair<std::string, std::string>> env_overrides;
    bool clear_env = false;
    bool capture_stdout = false;
    bool capture_stderr = false;
};

// Each object owns one direct child. Do not reap it elsewhere or use the same
// object concurrently. Destruction or move assignment kills and reaps any
// remaining child and closes its pipes; it does not wait for descendants.
class Process
{
public:
    Process();
    ~Process();
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    Process(Process&& other) noexcept;
    Process& operator=(Process&& other) noexcept;

    // Arguments are UTF-8 and the launcher does not invoke a shell. When reusing
    // an exited process, a successful launch discards its old capture pipes.
    // On POSIX, the caller must serialize changes to the parent environment.
    bool Launch(const std::vector<std::string>& argv, const ProcessOptions& options = ProcessOptions(),
                ErrorCode* out_err = nullptr);

    // These replace out_data and read until EOF. If both streams are captured
    // use WaitAndCapture to drain them together without blocking the child.
    bool ReadStdout(std::string& out_data, ErrorCode* out_err = nullptr);
    bool ReadStderr(std::string& out_data, ErrorCode* out_err = nullptr);

    // Wait does not drain pipes. A POSIX signal exit is reported as 128 + signal.
    bool Wait(int32& out_exit_code, ErrorCode* out_err = nullptr);
    // On timeout returns false with out_exited == false and kTimedOut.
    bool WaitFor(uint32 timeout_ms, int32& out_exit_code, bool& out_exited, ErrorCode* out_err = nullptr);

    // Drains both streams, including captured streams whose output is discarded
    // (null pointer). Replaces output strings; partial bytes are retained on
    // timeout or error. Call again to read the remaining bytes.
    bool WaitAndCapture(int32& out_exit_code, std::string* out_stdout, std::string* out_stderr,
                        int32 timeout_ms = -1, ErrorCode* out_err = nullptr);

    bool Kill(ErrorCode* out_err = nullptr);
    bool IsRunning() const;
    uint64 Pid() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}

#endif
