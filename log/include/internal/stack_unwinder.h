#ifndef COMM_LOG_STACK_UNWINDER_H
#define COMM_LOG_STACK_UNWINDER_H

#include "comm_types.h"
#include <stddef.h>

#if defined(__GNUC__) || defined(__clang__)
#define COMM_LOG_NOINLINE __attribute__((noinline))
#define COMM_LOG_PREVENT_TAIL_CALL() __asm__ volatile("" ::: "memory")
#else
#define COMM_LOG_NOINLINE
#define COMM_LOG_PREVENT_TAIL_CALL() ((void)0)
#endif

namespace comm_log
{

struct ArchRegisters
{
    uint64 pc;
    uint64 lr;
    uint64 sp;
    uint64 fp;
    bool has_pc;
    bool has_lr;
    bool has_sp;
    bool has_fp;
};

class StackUnwinder
{
public:
    /**
     * 预热底层栈回溯运行时（如触发 glibc 延迟加载 libgcc_s 及 PLT 符号解析），
     * 必须在初始化阶段的正常上下文中调用，避免首次发生在信号处理器内。
     */
    static void Warmup();

    /**
     * 捕获当前线程调用栈地址（异步信号安全路径，无堆分配、无锁）。
     * @param frames      输出地址数组
     * @param max_frames  数组最大容量
     * @param skip_frames 额外跳过的上层栈帧数（不含本函数自身）
     * @return 实际写入 frames 的帧数
     */
    static size_t Capture(void** frames, size_t max_frames, size_t skip_frames);

    /**
     * 从信号处理器传入的 ucontext_t 指针提取关键寄存器。
     */
    static void ExtractRegisters(const void* ucontext_ptr, ArchRegisters& regs);

    /**
     * 返回当前编译启用的栈回溯后端名称。
     */
    static const char* BackendName();
};

}

#endif
