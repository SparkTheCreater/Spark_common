#include "comm_poll.h"
#include "comm_types.h"

namespace comm
{
int32 Poller::WaitNative(int32 timeout_ms, std::vector<PollEntry>& out_ready, ErrorCode& out_err) const
{
    std::vector<WSAPOLLFD> native;
    native.reserve(entries_.size());
    for (const PollEntry& entry : entries_)
    {
        const short events = static_cast<short>(((entry.events & kPollRead) ? POLLRDNORM : 0) |
                                                 ((entry.events & kPollWrite) ? POLLWRNORM : 0));
        native.push_back(WSAPOLLFD{static_cast<SOCKET>(entry.fd), events, 0});
    }
    const int count = ::WSAPoll(native.data(), static_cast<ULONG>(native.size()), timeout_ms);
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
            const uint32 flags = ((events & POLLRDNORM) ? kPollRead : kPollNone) |
                                 ((events & POLLWRNORM) ? kPollWrite : kPollNone) |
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
}
