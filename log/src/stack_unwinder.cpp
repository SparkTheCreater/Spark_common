#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "internal/stack_unwinder.h"

#include <string.h>

#if defined(__linux__)
#include <ucontext.h>
#if defined(COMM_LOG_UNWINDER_LIBUNWIND)
#define UNW_LOCAL_ONLY
#include <libunwind.h>
#elif defined(COMM_LOG_UNWINDER_GCC) || !defined(__GLIBC__)
#include <unwind.h>
#else
#include <execinfo.h>
#endif
#elif defined(__APPLE__)
#include <execinfo.h>
#include <sys/ucontext.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace comm_log
{

#if defined(__linux__) && (defined(COMM_LOG_UNWINDER_GCC) || !defined(__GLIBC__)) && !defined(COMM_LOG_UNWINDER_LIBUNWIND)
namespace
{

struct GccUnwindState
{
    void** frames;
    size_t max_frames;
    size_t skip_frames;
    size_t count;
};

_Unwind_Reason_Code GccUnwindCallback(struct _Unwind_Context* context, void* arg)
{
    GccUnwindState* state = static_cast<GccUnwindState*>(arg);
    uintptr_t ip = _Unwind_GetIP(context);
    if (ip == 0)
    {
        return _URC_NO_REASON;
    }
    if (state->skip_frames > 0)
    {
        --state->skip_frames;
        return _URC_NO_REASON;
    }
    if (state->count < state->max_frames)
    {
        state->frames[state->count++] = reinterpret_cast<void*>(ip);
        return _URC_NO_REASON;
    }
    return _URC_END_OF_STACK;
}

}
#endif

void StackUnwinder::Warmup()
{
#if defined(__linux__) || defined(__APPLE__)
    // 提前在正常上下文触发 libgcc_s / dyld 加载与符号解析，防止首次发生在信号处理器内导致死锁
    void* dummy[4];
    (void)Capture(dummy, 4, 0);
    COMM_LOG_PREVENT_TAIL_CALL();
#endif
}

COMM_LOG_NOINLINE
size_t StackUnwinder::Capture(void** frames, size_t max_frames, size_t skip_frames)
{
    if (!frames || max_frames == 0)
    {
        return 0;
    }

#if defined(__linux__)
#if defined(COMM_LOG_UNWINDER_LIBUNWIND)
    unw_context_t uc;
    unw_cursor_t cursor;
    if (unw_getcontext(&uc) != 0 || unw_init_local(&cursor, &uc) != 0)
    {
        return 0;
    }
    // unw_step() 首次步进即进入 Capture 的直接调用方，因此不需要再额外 +1 跳过 Capture 自身
    size_t total_skip = skip_frames;
    size_t out_count = 0;
    while (unw_step(&cursor) > 0)
    {
        unw_word_t ip = 0;
        if (unw_get_reg(&cursor, UNW_REG_IP, &ip) != 0 || ip == 0)
        {
            continue;
        }
        if (total_skip > 0)
        {
            --total_skip;
            continue;
        }
        frames[out_count++] = reinterpret_cast<void*>(static_cast<uintptr_t>(ip));
        if (out_count >= max_frames)
        {
            break;
        }
    }
    return out_count;

#elif defined(COMM_LOG_UNWINDER_GCC) || !defined(__GLIBC__)
    GccUnwindState state;
    state.frames = frames;
    state.max_frames = max_frames;
    state.skip_frames = skip_frames + 1;
    state.count = 0;
    _Unwind_Backtrace(&GccUnwindCallback, &state);
    return state.count;

#else
    static const size_t kRawBufferMax = 96;
    void* raw_frames[kRawBufferMax];
    size_t total_skip = skip_frames + 1;
    size_t want = max_frames + total_skip;
    if (want > kRawBufferMax)
    {
        want = kRawBufferMax;
    }
    int raw_count = ::backtrace(raw_frames, static_cast<int>(want));
    if (raw_count <= 0)
    {
        return 0;
    }
    size_t count = static_cast<size_t>(raw_count);
    if (count <= total_skip)
    {
        return 0;
    }
    size_t copy_count = count - total_skip;
    if (copy_count > max_frames)
    {
        copy_count = max_frames;
    }
    for (size_t i = 0; i < copy_count; ++i)
    {
        frames[i] = raw_frames[total_skip + i];
    }
    return copy_count;
#endif
#elif defined(__APPLE__)
    static const size_t kRawBufferMax = 96;
    void* raw_frames[kRawBufferMax];
    size_t total_skip = skip_frames + 1;
    size_t want = max_frames + total_skip;
    if (want > kRawBufferMax)
    {
        want = kRawBufferMax;
    }
    int raw_count = ::backtrace(raw_frames, static_cast<int>(want));
    if (raw_count <= 0)
    {
        return 0;
    }
    size_t count = static_cast<size_t>(raw_count);
    if (count <= total_skip)
    {
        return 0;
    }
    size_t copy_count = count - total_skip;
    if (copy_count > max_frames)
    {
        copy_count = max_frames;
    }
    for (size_t i = 0; i < copy_count; ++i)
    {
        frames[i] = raw_frames[total_skip + i];
    }
    return copy_count;
#elif defined(_WIN32)
    static const size_t kWinMaxTotalFrames = 62;
    size_t total_skip = skip_frames + 1;
    if (total_skip >= kWinMaxTotalFrames)
    {
        return 0;
    }
    size_t cap = max_frames;
    if (total_skip + cap > kWinMaxTotalFrames)
    {
        cap = kWinMaxTotalFrames - total_skip;
    }
    USHORT captured = ::CaptureStackBackTrace(static_cast<DWORD>(total_skip),
                                              static_cast<DWORD>(cap),
                                              frames,
                                              NULL);
    return static_cast<size_t>(captured);
#else
    (void)skip_frames;
    return 0;
#endif
}

void StackUnwinder::ExtractRegisters(const void* ucontext_ptr, ArchRegisters& regs)
{
    memset(&regs, 0, sizeof(regs));
    if (!ucontext_ptr)
    {
        return;
    }
#if defined(__linux__)
    const ucontext_t* uc = static_cast<const ucontext_t*>(ucontext_ptr);
#if defined(__aarch64__)
    regs.pc = static_cast<uint64>(uc->uc_mcontext.pc);
    regs.lr = static_cast<uint64>(uc->uc_mcontext.regs[30]);
    regs.sp = static_cast<uint64>(uc->uc_mcontext.sp);
    regs.fp = static_cast<uint64>(uc->uc_mcontext.regs[29]);
    regs.has_pc = true;
    regs.has_lr = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(__arm__)
    regs.pc = static_cast<uint64>(uc->uc_mcontext.arm_pc);
    regs.lr = static_cast<uint64>(uc->uc_mcontext.arm_lr);
    regs.sp = static_cast<uint64>(uc->uc_mcontext.arm_sp);
    regs.fp = static_cast<uint64>(uc->uc_mcontext.arm_fp);
    regs.has_pc = true;
    regs.has_lr = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(__x86_64__) && defined(REG_RIP)
    regs.pc = static_cast<uint64>(uc->uc_mcontext.gregs[REG_RIP]);
    regs.sp = static_cast<uint64>(uc->uc_mcontext.gregs[REG_RSP]);
    regs.fp = static_cast<uint64>(uc->uc_mcontext.gregs[REG_RBP]);
    regs.has_pc = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(__i386__) && defined(REG_EIP)
    regs.pc = static_cast<uint64>(uc->uc_mcontext.gregs[REG_EIP]);
    regs.sp = static_cast<uint64>(uc->uc_mcontext.gregs[REG_ESP]);
    regs.fp = static_cast<uint64>(uc->uc_mcontext.gregs[REG_EBP]);
    regs.has_pc = true;
    regs.has_sp = true;
    regs.has_fp = true;
#else
    (void)uc;
#endif
#elif defined(__APPLE__)
    const ucontext_t* uc = static_cast<const ucontext_t*>(ucontext_ptr);
    if (!uc->uc_mcontext)
    {
        return;
    }
#if defined(__arm64__) || defined(__aarch64__)
    regs.pc = static_cast<uint64>(uc->uc_mcontext->__ss.__pc);
    regs.lr = static_cast<uint64>(uc->uc_mcontext->__ss.__lr);
    regs.sp = static_cast<uint64>(uc->uc_mcontext->__ss.__sp);
    regs.fp = static_cast<uint64>(uc->uc_mcontext->__ss.__fp);
    regs.has_pc = true;
    regs.has_lr = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(__x86_64__)
    regs.pc = static_cast<uint64>(uc->uc_mcontext->__ss.__rip);
    regs.sp = static_cast<uint64>(uc->uc_mcontext->__ss.__rsp);
    regs.fp = static_cast<uint64>(uc->uc_mcontext->__ss.__rbp);
    regs.has_pc = true;
    regs.has_sp = true;
    regs.has_fp = true;
#else
    (void)uc;
#endif
#elif defined(_WIN32)
    const CONTEXT* ctx = static_cast<const CONTEXT*>(ucontext_ptr);
#if defined(_M_X64) || defined(__x86_64__)
    regs.pc = static_cast<uint64>(ctx->Rip);
    regs.sp = static_cast<uint64>(ctx->Rsp);
    regs.fp = static_cast<uint64>(ctx->Rbp);
    regs.has_pc = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(_M_IX86) || defined(__i386__)
    regs.pc = static_cast<uint64>(ctx->Eip);
    regs.sp = static_cast<uint64>(ctx->Esp);
    regs.fp = static_cast<uint64>(ctx->Ebp);
    regs.has_pc = true;
    regs.has_sp = true;
    regs.has_fp = true;
#elif defined(_M_ARM64) || defined(__aarch64__)
    regs.pc = static_cast<uint64>(ctx->Pc);
    regs.lr = static_cast<uint64>(ctx->Lr);
    regs.sp = static_cast<uint64>(ctx->Sp);
    regs.fp = static_cast<uint64>(ctx->Fp);
    regs.has_pc = true;
    regs.has_lr = true;
    regs.has_sp = true;
    regs.has_fp = true;
#else
    (void)ctx;
#endif
#else
    (void)ucontext_ptr;
#endif
}

const char* StackUnwinder::BackendName()
{
#if defined(__linux__)
#if defined(COMM_LOG_UNWINDER_LIBUNWIND)
    return "libunwind";
#elif defined(COMM_LOG_UNWINDER_GCC) || !defined(__GLIBC__)
    return "gcc-unwind";
#else
    return "execinfo";
#endif
#elif defined(__APPLE__)
    return "execinfo";
#elif defined(_WIN32)
    return "win32-capture";
#else
    return "stub";
#endif
}

}
