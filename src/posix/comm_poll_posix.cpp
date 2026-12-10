#include "comm_poll.h"

#include <chrono>
#include <climits>
#include <thread>

#if defined(COMM_OS_POSIX)
#include <poll.h>
#endif

namespace comm
{
std::vector<PollEntry>::iterator Poller::Find(PollHandle fd)
{
    for (auto entry = entries_.begin(); entry != entries_.end(); ++entry)
    {
        if (entry->fd == fd)
        {
            return entry;
        }
    }
    return entries_.end();
}

bool Poller::Add(PollHandle fd, uint32 events, void* user_data, ErrorCode* out_err)
{
    if (fd == kInvalidPollHandle
#if defined(COMM_OS_POSIX)
        || fd < 0 || fd > INT_MAX
#endif
    )
    {
        SetError(out_err, ErrorCode::kInvalidArg);
        return false;
    }
    if (Find(fd) != entries_.end())
    {
        SetError(out_err, ErrorCode::kAlreadyExists);
        return false;
    }
    entries_.push_back(PollEntry{fd, events, 0, user_data});
    SetError(out_err, ErrorCode::kOk);
    return true;
}

bool Poller::Update(PollHandle fd, uint32 events, void* user_data, ErrorCode* out_err)
{
    const auto entry = Find(fd);
    if (entry == entries_.end())
    {
        SetError(out_err, ErrorCode::kNotFound);
        return false;
    }
    entry->events = events;
    entry->user_data = user_data;
    SetError(out_err, ErrorCode::kOk);
    return true;
}

bool Poller::Remove(PollHandle fd, ErrorCode* out_err)
{
    const auto entry = Find(fd);
    if (entry == entries_.end())
    {
        SetError(out_err, ErrorCode::kNotFound);
        return false;
    }
    entries_.erase(entry);
    SetError(out_err, ErrorCode::kOk);
    return true;
}

void Poller::Clear()
{
    entries_.clear();
}

size_t Poller::Size() const
{
    return entries_.size();
}

int32 Poller::Wait(int32 timeout_ms, std::vector<PollEntry>& out_ready, ErrorCode* out_err)
{
    out_ready.clear();
    if (entries_.empty())
    {
        if (timeout_ms < 0)
        {
            SetError(out_err, ErrorCode::kInvalidArg);
            return RET_ERROR;
        }
        if (timeout_ms > 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        }
        SetError(out_err, ErrorCode::kOk);
        return 0;
    }

    if (entries_.size() > static_cast<size_t>(INT_MAX))
    {
        SetError(out_err, ErrorCode::kOverflow);
        return RET_ERROR;
    }
    typedef std::chrono::steady_clock Clock;
    typedef std::chrono::milliseconds Millis;
    const auto deadline = Clock::now() + Millis(timeout_ms > 0 ? timeout_ms : 0);
    int32 remaining = timeout_ms < 0 ? -1 : timeout_ms;
    for (;;)
    {
        ErrorCode error = ErrorCode::kOk;
        const int32 count = WaitNative(remaining, out_ready, error);
        if (count >= 0 || error != ErrorCode::kInterrupted)
        {
            SetError(out_err, error);
            return count;
        }
        if (timeout_ms >= 0)
        {
            const auto time_left = deadline - Clock::now();
            if (time_left <= Clock::duration::zero())
            {
                SetError(out_err, ErrorCode::kOk);
                return 0;
            }
            const auto rounded = std::chrono::duration_cast<Millis>(time_left);
            remaining = static_cast<int32>(rounded.count() + (rounded < time_left ? 1 : 0));
        }
    }
}

#if defined(COMM_OS_POSIX)
int32 Poller::WaitNative(int32 timeout_ms, std::vector<PollEntry>& out_ready, ErrorCode& out_err) const
{
    std::vector<pollfd> native;
    native.reserve(entries_.size());
    for (const PollEntry& entry : entries_)
    {
        const short events = static_cast<short>(((entry.events & kPollRead) ? POLLIN : 0) |
                                                 ((entry.events & kPollWrite) ? POLLOUT : 0));
        native.push_back(pollfd{static_cast<int>(entry.fd), events, 0});
    }
    const int count = ::poll(native.data(), static_cast<nfds_t>(native.size()), timeout_ms);
    if (count < 0)
    {
        out_err = LastSocketError();
        return RET_ERROR;
    }
    if (count > 0)
    {
        out_ready.reserve(static_cast<size_t>(count));
        for (size_t i = 0; i < native.size(); ++i)
        {
            const short events = native[i].revents;
            const uint32 flags = ((events & POLLIN) ? kPollRead : kPollNone) |
                                 ((events & POLLOUT) ? kPollWrite : kPollNone) |
                                 ((events & POLLERR) ? kPollErr : kPollNone) |
                                 ((events & POLLHUP) ? kPollHup : kPollNone) |
                                 ((events & POLLNVAL) ? kPollInvalid : kPollNone);
            if (flags != kPollNone)
            {
                PollEntry ready = entries_[i];
                ready.revents = flags;
                out_ready.push_back(ready);
            }
        }
    }
    return static_cast<int32>(out_ready.size());
}
#endif
}
