#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "internal/symbol_resolver.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <cxxabi.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif
#ifndef NT_GNU_BUILD_ID
#define NT_GNU_BUILD_ID 3
#endif
#elif defined(__APPLE__)
#include <cxxabi.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#include <mutex>
#endif

namespace comm_log
{

namespace
{

void CopyBounded(char* dst, size_t cap, const char* src)
{
    if (!dst || cap == 0)
    {
        return;
    }
    if (!src)
    {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap)
    {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

const char* ExtractBaseName(const char* path)
{
    if (!path || path[0] == '\0')
    {
        return "";
    }
    const char* slash = strrchr(path, '/');
    const char* bslash = strrchr(path, '\\');
    const char* last = slash;
    if (bslash && (!last || bslash > last))
    {
        last = bslash;
    }
    return (last && last[1] != '\0') ? (last + 1) : path;
}

#if defined(__linux__) || defined(__APPLE__)
void BytesToHex(const uint8* data, size_t len, char* out, size_t out_cap)
{
    static const char kHex[] = "0123456789abcdef";
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 2 < out_cap; ++i)
    {
        out[pos++] = kHex[(data[i] >> 4) & 0x0f];
        out[pos++] = kHex[data[i] & 0x0f];
    }
    out[pos] = '\0';
}
#endif

#if defined(__linux__)
bool ReadExactAt(int fd, off_t offset, void* buf, size_t size)
{
    if (::lseek(fd, offset, SEEK_SET) < 0)
    {
        return false;
    }
    uint8* p = static_cast<uint8*>(buf);
    size_t remaining = size;
    while (remaining > 0)
    {
        ssize_t n = ::read(fd, p, remaining);
        if (n <= 0)
        {
            return false;
        }
        p += n;
        remaining -= static_cast<size_t>(n);
    }
    return true;
}

int ParseHexAddr(const char* s, const char** end, uintptr_t* out)
{
    if (!s || *s == '\0')
    {
        return -1;
    }
    uintptr_t val = 0;
    const char* p = s;
    while (*p != '\0')
    {
        unsigned digit = 0;
        if (*p >= '0' && *p <= '9')
        {
            digit = static_cast<unsigned>(*p - '0');
        }
        else if (*p >= 'a' && *p <= 'f')
        {
            digit = static_cast<unsigned>(*p - 'a' + 10);
        }
        else if (*p >= 'A' && *p <= 'F')
        {
            digit = static_cast<unsigned>(*p - 'A' + 10);
        }
        else
        {
            break;
        }
        val = (val << 4) | digit;
        ++p;
    }
    if (p == s)
    {
        return -1;
    }
    *out = val;
    *end = p;
    return 0;
}

struct PhdrWalkCtx
{
    SymbolResolver* resolver;
    bool seen_main;
};

int PhdrCallbackImpl(struct dl_phdr_info* info, size_t size, void* data)
{
    (void)size;
    PhdrWalkCtx* ctx = static_cast<PhdrWalkCtx*>(data);
    if (!info || !ctx || !ctx->resolver)
    {
        return 0;
    }

    bool is_main = false;
    const char* mod_name = "[vdso]";
    if (info->dlpi_name == NULL || info->dlpi_name[0] == '\0')
    {
        if (!ctx->seen_main)
        {
            is_main = true;
            ctx->seen_main = true;
            const char* exe_name = ctx->resolver->ExeName();
            mod_name = (exe_name && exe_name[0] != '\0') ? exe_name : "main";
        }
    }
    else
    {
        mod_name = ExtractBaseName(info->dlpi_name);
    }

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i)
    {
        const ElfW(Phdr)& phdr = info->dlpi_phdr[i];
        if (phdr.p_type != PT_LOAD || (phdr.p_flags & PF_X) == 0 || phdr.p_memsz == 0)
        {
            continue;
        }
        uintptr_t seg_start = static_cast<uintptr_t>(info->dlpi_addr + phdr.p_vaddr);
        uintptr_t seg_end = seg_start + static_cast<uintptr_t>(phdr.p_memsz);
        ctx->resolver->AddModuleSegment(seg_start,
                                        seg_end,
                                        static_cast<uintptr_t>(info->dlpi_addr),
                                        mod_name,
                                        is_main);
    }
    return 0;
}
#endif

}

SymbolResolver::SymbolResolver()
    : m_module_count(0)
{
    m_exe_path[0] = '\0';
    m_exe_name[0] = '\0';
    m_build_id[0] = '\0';
    memset(m_modules, 0, sizeof(m_modules));
}

void SymbolResolver::Refresh()
{
    m_module_count = 0;
    m_exe_path[0] = '\0';
    m_exe_name[0] = '\0';
    m_build_id[0] = '\0';
    memset(m_modules, 0, sizeof(m_modules));

    LoadExePath();
    LoadMainBuildId();

#if defined(__linux__)
    PhdrWalkCtx ctx;
    ctx.resolver = this;
    ctx.seen_main = false;
    ::dl_iterate_phdr(&PhdrCallbackImpl, &ctx);
    if (m_module_count == 0)
    {
        FallbackLoadFromProcMaps();
    }
#elif defined(__APPLE__)
    uint32_t img_count = ::_dyld_image_count();
    for (uint32_t i = 0; i < img_count; ++i)
    {
        const struct mach_header* mh = ::_dyld_get_image_header(i);
        if (!mh)
        {
            continue;
        }
        uintptr_t slide = static_cast<uintptr_t>(::_dyld_get_image_vmaddr_slide(i));
        bool is_main = (i == 0);
        const char* img_name = is_main ? m_exe_name : ExtractBaseName(::_dyld_get_image_name(i));
        if (!img_name || img_name[0] == '\0')
        {
            img_name = is_main ? "main" : "unknown";
        }

        const uint8* ptr = NULL;
        uint32_t ncmds = 0;
        if (mh->magic == MH_MAGIC_64)
        {
            const struct mach_header_64* mh64 = reinterpret_cast<const struct mach_header_64*>(mh);
            ptr = reinterpret_cast<const uint8*>(mh64 + 1);
            ncmds = mh64->ncmds;
        }
        else if (mh->magic == MH_MAGIC)
        {
            ptr = reinterpret_cast<const uint8*>(mh + 1);
            ncmds = mh->ncmds;
        }
        else
        {
            continue;
        }

        for (uint32_t c = 0; c < ncmds; ++c)
        {
            const struct load_command* lc = reinterpret_cast<const struct load_command*>(ptr);
            if (lc->cmdsize < sizeof(struct load_command))
            {
                break;
            }
            if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(struct segment_command_64))
            {
                const struct segment_command_64* seg =
                    reinterpret_cast<const struct segment_command_64*>(ptr);
                if ((seg->initprot & VM_PROT_EXECUTE) != 0 && seg->vmsize > 0)
                {
                    uintptr_t start = static_cast<uintptr_t>(seg->vmaddr) + slide;
                    uintptr_t end = start + static_cast<uintptr_t>(seg->vmsize);
                    AddModuleSegment(start, end, slide, img_name, is_main);
                }
            }
            else if (lc->cmd == LC_SEGMENT && lc->cmdsize >= sizeof(struct segment_command))
            {
                const struct segment_command* seg =
                    reinterpret_cast<const struct segment_command*>(ptr);
                if ((seg->initprot & VM_PROT_EXECUTE) != 0 && seg->vmsize > 0)
                {
                    uintptr_t start = static_cast<uintptr_t>(seg->vmaddr) + slide;
                    uintptr_t end = start + static_cast<uintptr_t>(seg->vmsize);
                    AddModuleSegment(start, end, slide, img_name, is_main);
                }
            }
            ptr += lc->cmdsize;
        }
    }
#elif defined(_WIN32)
    HMODULE main_mod = ::GetModuleHandleA(NULL);
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, ::GetCurrentProcessId());
    if (snap != INVALID_HANDLE_VALUE)
    {
        MODULEENTRY32 me;
        me.dwSize = sizeof(me);
        if (::Module32First(snap, &me))
        {
            do
            {
                uintptr_t start = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                uintptr_t end = start + static_cast<uintptr_t>(me.modBaseSize);
                bool is_main = (main_mod != NULL && me.hModule == main_mod);
                AddModuleSegment(start, end, start, me.szModule, is_main);
            }
            while (::Module32Next(snap, &me));
        }
        ::CloseHandle(snap);
    }
#endif
}

void SymbolResolver::LoadExePath()
{
#if defined(__linux__)
    ssize_t n = ::readlink("/proc/self/exe", m_exe_path, sizeof(m_exe_path) - 1);
    if (n > 0)
    {
        m_exe_path[n] = '\0';
        CopyBounded(m_exe_name, sizeof(m_exe_name), ExtractBaseName(m_exe_path));
    }
    else
    {
        CopyBounded(m_exe_name, sizeof(m_exe_name), "unknown_exe");
    }
#elif defined(__APPLE__)
    uint32_t size = static_cast<uint32_t>(sizeof(m_exe_path));
    if (::_NSGetExecutablePath(m_exe_path, &size) == 0)
    {
        m_exe_path[sizeof(m_exe_path) - 1] = '\0';
        CopyBounded(m_exe_name, sizeof(m_exe_name), ExtractBaseName(m_exe_path));
    }
    else
    {
        CopyBounded(m_exe_name, sizeof(m_exe_name), "unknown_exe");
    }
#elif defined(_WIN32)
    DWORD len = ::GetModuleFileNameA(NULL, m_exe_path, static_cast<DWORD>(sizeof(m_exe_path) - 1));
    if (len > 0 && len < sizeof(m_exe_path))
    {
        m_exe_path[len] = '\0';
        CopyBounded(m_exe_name, sizeof(m_exe_name), ExtractBaseName(m_exe_path));
    }
    else
    {
        CopyBounded(m_exe_name, sizeof(m_exe_name), "unknown_exe");
    }
#else
    CopyBounded(m_exe_name, sizeof(m_exe_name), "unknown_exe");
#endif
}

void SymbolResolver::LoadMainBuildId()
{
#if defined(__linux__)
    int fd = ::open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
    {
        return;
    }
    ElfW(Ehdr) ehdr;
    if (!ReadExactAt(fd, 0, &ehdr, sizeof(ehdr)) ||
        memcmp(ehdr.e_ident, ELFMAG, SELFMAG) != 0 ||
        ehdr.e_phentsize < sizeof(ElfW(Phdr)))
    {
        ::close(fd);
        return;
    }

    for (uint16 i = 0; i < ehdr.e_phnum; ++i)
    {
        ElfW(Phdr) phdr;
        off_t ph_off = static_cast<off_t>(ehdr.e_phoff) +
                       static_cast<off_t>(i) * static_cast<off_t>(ehdr.e_phentsize);
        if (!ReadExactAt(fd, ph_off, &phdr, sizeof(phdr)))
        {
            break;
        }
        if (phdr.p_type != PT_NOTE || phdr.p_filesz == 0 || phdr.p_filesz > 4096)
        {
            continue;
        }

        uint8 note_buf[4096];
        if (!ReadExactAt(fd, static_cast<off_t>(phdr.p_offset), note_buf, static_cast<size_t>(phdr.p_filesz)))
        {
            continue;
        }

        size_t offset = 0;
        size_t limit = static_cast<size_t>(phdr.p_filesz);
        while (offset + sizeof(ElfW(Nhdr)) <= limit)
        {
            ElfW(Nhdr) nhdr;
            memcpy(&nhdr, note_buf + offset, sizeof(nhdr));
            offset += sizeof(ElfW(Nhdr));

            size_t name_aligned = (static_cast<size_t>(nhdr.n_namesz) + 3U) & ~3U;
            size_t desc_aligned = (static_cast<size_t>(nhdr.n_descsz) + 3U) & ~3U;
            if (offset + name_aligned > limit ||
                offset + name_aligned + desc_aligned > limit)
            {
                break;
            }

            const char* note_name = reinterpret_cast<const char*>(note_buf + offset);
            const uint8* note_desc = note_buf + offset + name_aligned;
            if (nhdr.n_type == NT_GNU_BUILD_ID &&
                nhdr.n_namesz >= 4 &&
                memcmp(note_name, "GNU", 4) == 0 &&
                nhdr.n_descsz > 0 &&
                nhdr.n_descsz <= 32)
            {
                BytesToHex(note_desc, static_cast<size_t>(nhdr.n_descsz), m_build_id, sizeof(m_build_id));
                ::close(fd);
                return;
            }
            offset += name_aligned + desc_aligned;
        }
    }
    ::close(fd);
#elif defined(__APPLE__)
    const struct mach_header* mh = ::_dyld_get_image_header(0);
    if (!mh)
    {
        return;
    }
    const uint8* ptr = NULL;
    uint32_t ncmds = 0;
    if (mh->magic == MH_MAGIC_64)
    {
        const struct mach_header_64* mh64 = reinterpret_cast<const struct mach_header_64*>(mh);
        ptr = reinterpret_cast<const uint8*>(mh64 + 1);
        ncmds = mh64->ncmds;
    }
    else if (mh->magic == MH_MAGIC)
    {
        ptr = reinterpret_cast<const uint8*>(mh + 1);
        ncmds = mh->ncmds;
    }
    else
    {
        return;
    }
    for (uint32_t c = 0; c < ncmds; ++c)
    {
        const struct load_command* lc = reinterpret_cast<const struct load_command*>(ptr);
        if (lc->cmdsize < sizeof(struct load_command))
        {
            break;
        }
        if (lc->cmd == LC_UUID && lc->cmdsize >= sizeof(struct uuid_command))
        {
            const struct uuid_command* ucmd = reinterpret_cast<const struct uuid_command*>(ptr);
            BytesToHex(ucmd->uuid, 16, m_build_id, sizeof(m_build_id));
            return;
        }
        ptr += lc->cmdsize;
    }
#endif
}

void SymbolResolver::AddModuleSegment(uintptr_t start,
                                      uintptr_t end,
                                      uintptr_t load_bias,
                                      const char* name,
                                      bool is_main)
{
    if (m_module_count >= kMaxModules || end <= start)
    {
        return;
    }
    ModuleSegment& seg = m_modules[m_module_count++];
    seg.start = start;
    seg.end = end;
    seg.load_bias = load_bias;
    seg.is_main = is_main;
    CopyBounded(seg.name, sizeof(seg.name), name);
}

#if defined(__linux__)
void SymbolResolver::FallbackLoadFromProcMaps()
{
    if (m_exe_path[0] == '\0')
    {
        return;
    }

    uintptr_t load_delta = 0;
    bool have_delta = false;
    int fd = ::open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        ElfW(Ehdr) ehdr;
        if (ReadExactAt(fd, 0, &ehdr, sizeof(ehdr)) &&
            memcmp(ehdr.e_ident, ELFMAG, SELFMAG) == 0 &&
            ehdr.e_phentsize >= sizeof(ElfW(Phdr)))
        {
            for (uint16 i = 0; i < ehdr.e_phnum; ++i)
            {
                ElfW(Phdr) phdr;
                off_t ph_off = static_cast<off_t>(ehdr.e_phoff) +
                               static_cast<off_t>(i) * static_cast<off_t>(ehdr.e_phentsize);
                if (!ReadExactAt(fd, ph_off, &phdr, sizeof(phdr)))
                {
                    break;
                }
                if (phdr.p_type == PT_LOAD)
                {
                    load_delta = static_cast<uintptr_t>(phdr.p_vaddr) -
                                 static_cast<uintptr_t>(phdr.p_offset);
                    have_delta = true;
                    break;
                }
            }
        }
        ::close(fd);
    }

    FILE* fp = fopen("/proc/self/maps", "r");
    if (!fp)
    {
        return;
    }
    char line[512];
    while (fgets(line, sizeof(line), fp) != NULL)
    {
        const char* p = line;
        uintptr_t start = 0;
        uintptr_t end = 0;
        uintptr_t offset = 0;
        if (ParseHexAddr(p, &p, &start) != 0 || *p != '-')
        {
            continue;
        }
        ++p;
        if (ParseHexAddr(p, &p, &end) != 0)
        {
            continue;
        }
        while (*p == ' ')
        {
            ++p;
        }
        if (p[0] == '\0' || p[1] == '\0' || p[2] != 'x')
        {
            continue;
        }
        while (*p != '\0' && *p != ' ')
        {
            ++p;
        }
        while (*p == ' ')
        {
            ++p;
        }
        if (ParseHexAddr(p, &p, &offset) != 0)
        {
            continue;
        }
        if (strstr(line, m_exe_path) == NULL)
        {
            continue;
        }
        uintptr_t bias = 0;
        if (have_delta && start >= offset + load_delta)
        {
            bias = start - offset - load_delta;
        }
        AddModuleSegment(start, end, bias, m_exe_name, true);
    }
    fclose(fp);
}
#endif

bool SymbolResolver::Resolve(uintptr_t addr, ResolvedFrame& out) const
{
    out.runtime_addr = addr;
    out.file_offset = 0;
    out.module_name = "";
    out.is_main = false;
    out.matched = false;

    for (size_t i = 0; i < m_module_count; ++i)
    {
        const ModuleSegment& seg = m_modules[i];
        if (addr >= seg.start && addr < seg.end)
        {
            out.file_offset = addr - seg.load_bias;
            out.module_name = seg.name;
            out.is_main = seg.is_main;
            out.matched = true;
            return true;
        }
    }
    return false;
}

void SymbolResolver::FormatReadableSymbol(uintptr_t addr,
                                          const ResolvedFrame& resolved,
                                          char* out,
                                          size_t out_cap)
{
    if (!out || out_cap == 0)
    {
        return;
    }

    char func_part[256];
    func_part[0] = '\0';

#if defined(__linux__) && defined(__GLIBC__)
    void* addr_ptr = reinterpret_cast<void*>(addr);
    char** syms = ::backtrace_symbols(&addr_ptr, 1);
    if (syms && syms[0])
    {
        // 典型 glibc 格式: "module(mangled_name+0x1a) [0x...]"
        const char* lparen = strchr(syms[0], '(');
        const char* rparen = lparen ? strchr(lparen + 1, ')') : NULL;
        if (lparen && rparen && rparen > lparen + 1)
        {
            const char* plus = strchr(lparen + 1, '+');
            size_t name_len = (plus && plus < rparen)
                                  ? static_cast<size_t>(plus - (lparen + 1))
                                  : static_cast<size_t>(rparen - (lparen + 1));
            if (name_len > 0 && name_len < sizeof(func_part))
            {
                char mangled[256];
                memcpy(mangled, lparen + 1, name_len);
                mangled[name_len] = '\0';

                int status = -1;
                char* demangled = abi::__cxa_demangle(mangled, NULL, NULL, &status);
                const char* display_name = (status == 0 && demangled) ? demangled : mangled;
                CopyBounded(func_part, sizeof(func_part), display_name);
                if (plus && plus < rparen)
                {
                    size_t used = strlen(func_part);
                    size_t off_len = static_cast<size_t>(rparen - plus);
                    if (used + 1 < sizeof(func_part))
                    {
                        size_t avail = sizeof(func_part) - 1 - used;
                        size_t copy_n = off_len < avail ? off_len : avail;
                        memcpy(func_part + used, plus, copy_n);
                        func_part[used + copy_n] = '\0';
                    }
                }
                if (demangled)
                {
                    free(demangled);
                }
            }
        }
    }
    if (syms)
    {
        free(syms);
    }
#elif defined(__APPLE__)
    Dl_info dli;
    if (::dladdr(reinterpret_cast<const void*>(addr), &dli) != 0 && dli.dli_sname != NULL)
    {
        int status = -1;
        char* demangled = abi::__cxa_demangle(dli.dli_sname, NULL, NULL, &status);
        const char* display_name = (status == 0 && demangled) ? demangled : dli.dli_sname;
        uintptr_t sym_addr = reinterpret_cast<uintptr_t>(dli.dli_saddr);
        if (addr >= sym_addr)
        {
            snprintf(func_part, sizeof(func_part), "%s+0x%llx",
                     display_name,
                     static_cast<unsigned long long>(addr - sym_addr));
        }
        else
        {
            CopyBounded(func_part, sizeof(func_part), display_name);
        }
        if (demangled)
        {
            free(demangled);
        }
    }
#elif defined(_WIN32)
    static std::mutex sym_mutex;
    static bool sym_ready = false;
    {
        std::lock_guard<std::mutex> guard(sym_mutex);
        HANDLE proc = ::GetCurrentProcess();
        if (!sym_ready)
        {
            ::SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
            sym_ready = (::SymInitialize(proc, NULL, TRUE) != FALSE);
        }
        if (sym_ready)
        {
            uint64 buf[(sizeof(SYMBOL_INFO) + MAX_SYM_NAME + sizeof(uint64) - 1) / sizeof(uint64)];
            SYMBOL_INFO* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
            memset(sym, 0, sizeof(SYMBOL_INFO));
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = MAX_SYM_NAME;
            DWORD64 disp = 0;
            if (::SymFromAddr(proc, static_cast<DWORD64>(addr), &disp, sym))
            {
                IMAGEHLP_LINE64 line_info;
                memset(&line_info, 0, sizeof(line_info));
                line_info.SizeOfStruct = sizeof(line_info);
                DWORD line_disp = 0;
                if (::SymGetLineFromAddr64(proc, static_cast<DWORD64>(addr), &line_disp, &line_info) &&
                    line_info.FileName != NULL)
                {
                    snprintf(func_part, sizeof(func_part), "%s+0x%llx (%s:%lu)",
                             sym->Name,
                             static_cast<unsigned long long>(disp),
                             ExtractBaseName(line_info.FileName),
                             static_cast<unsigned long>(line_info.LineNumber));
                }
                else
                {
                    snprintf(func_part, sizeof(func_part), "%s+0x%llx",
                             sym->Name,
                             static_cast<unsigned long long>(disp));
                }
            }
        }
    }
#endif

    if (resolved.matched)
    {
        if (func_part[0] != '\0')
        {
            snprintf(out, out_cap, "0x%llx [%s + 0x%llx] %s",
                     static_cast<unsigned long long>(addr),
                     resolved.module_name,
                     static_cast<unsigned long long>(resolved.file_offset),
                     func_part);
        }
        else
        {
            snprintf(out, out_cap, "0x%llx [%s + 0x%llx]",
                     static_cast<unsigned long long>(addr),
                     resolved.module_name,
                     static_cast<unsigned long long>(resolved.file_offset));
        }
    }
    else
    {
        if (func_part[0] != '\0')
        {
            snprintf(out, out_cap, "0x%llx [<unknown>] %s",
                     static_cast<unsigned long long>(addr),
                     func_part);
        }
        else
        {
            snprintf(out, out_cap, "0x%llx [<unknown>]",
                     static_cast<unsigned long long>(addr));
        }
    }
}

const char* SymbolResolver::ExePath() const
{
    return m_exe_path;
}

const char* SymbolResolver::ExeName() const
{
    return m_exe_name;
}

const char* SymbolResolver::BuildId() const
{
    return m_build_id;
}

size_t SymbolResolver::ModuleCount() const
{
    return m_module_count;
}

}
