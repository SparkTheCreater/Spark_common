#ifndef COMM_POLL_H
#define COMM_POLL_H

#include "comm_platform.h"
#include "comm_error.h"

#include <vector>

namespace comm
{
typedef intptr_t PollHandle;
static const PollHandle kInvalidPollHandle = static_cast<PollHandle>(-1);

enum PollEvent : uint32
{
    kPollNone = 0,
    kPollRead = 1u << 0,
    kPollWrite = 1u << 1,
    kPollErr = 1u << 2,
    kPollHup = 1u << 3,
    kPollInvalid = 1u << 4
};

struct PollEntry
{
    PollHandle fd;
    uint32 events;
    uint32 revents;
    void* user_data;
};

// Non-owning handle set. Callers must serialize access to a Poller.
class Poller
{
public:
    Poller() = default;
    Poller(const Poller&) = delete;
    Poller& operator=(const Poller&) = delete;
    Poller(Poller&&) = default;
    Poller& operator=(Poller&&) = default;

    bool Add(PollHandle fd, uint32 events, void* user_data = nullptr, ErrorCode* out_err = nullptr);
    bool Update(PollHandle fd, uint32 events, void* user_data = nullptr, ErrorCode* out_err = nullptr);
    bool Remove(PollHandle fd, ErrorCode* out_err = nullptr);
    void Clear();
    size_t Size() const;

    // Clears out_ready on entry. With no handles, nonnegative timeouts sleep
    // for the requested interval, and infinite waits fail with kInvalidArg.
    int32 Wait(int32 timeout_ms, std::vector<PollEntry>& out_ready, ErrorCode* out_err = nullptr);

private:
    std::vector<PollEntry>::iterator Find(PollHandle fd);
    int32 WaitNative(int32 timeout_ms, std::vector<PollEntry>& out_ready, ErrorCode& out_err) const;
    std::vector<PollEntry> entries_;
};
}

#endif
