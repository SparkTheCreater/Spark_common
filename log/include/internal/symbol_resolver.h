#ifndef COMM_LOG_SYMBOL_RESOLVER_H
#define COMM_LOG_SYMBOL_RESOLVER_H

#include "comm_types.h"
#include <stddef.h>
#include <stdint.h>

namespace comm_log
{

struct ModuleSegment
{
    uintptr_t start;
    uintptr_t end;
    uintptr_t load_bias;
    bool is_main;
    char name[96];
};

struct ResolvedFrame
{
    uintptr_t runtime_addr;
    uintptr_t file_offset;
    const char* module_name;
    bool is_main;
    bool matched;
};

class SymbolResolver
{
public:
    static const size_t kMaxModules = 512;

    SymbolResolver();

    /**
     * 在正常上下文刷新进程可执行文件信息、Build-ID 与各 ELF 模块映射快照。
     * 之后信号处理器仅对快照做只读无锁查找。
     */
    void Refresh();

    /**
     * 异步信号安全的只读地址解析：查找所属模块及可用于 addr2line 的文件偏移。
     */
    bool Resolve(uintptr_t addr, ResolvedFrame& out) const;

    /**
     * 非信号上下文的可读符号格式化（结合模块偏移与 C++ Demangle）。
     * 不可在异步信号处理器内调用。
     */
    static void FormatReadableSymbol(uintptr_t addr,
                                     const ResolvedFrame& resolved,
                                     char* out,
                                     size_t out_cap);

    const char* ExePath() const;
    const char* ExeName() const;
    const char* BuildId() const;
    size_t ModuleCount() const;

    void AddModuleSegment(uintptr_t start,
                          uintptr_t end,
                          uintptr_t load_bias,
                          const char* name,
                          bool is_main);

private:
    void LoadExePath();
    void LoadMainBuildId();

#if defined(__linux__)
    void FallbackLoadFromProcMaps();
#endif

private:
    char m_exe_path[256];
    char m_exe_name[96];
    char m_build_id[65];
    ModuleSegment m_modules[kMaxModules];
    size_t m_module_count;
};

}

#endif
