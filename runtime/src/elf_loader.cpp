#include "zen/elf_loader.h"

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <elf.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

namespace zen {

namespace {

constexpr uintptr_t kPageSize = 4096;
uintptr_t page_floor(uintptr_t v) { return v & ~(kPageSize - 1); }
uintptr_t page_ceil(uintptr_t v) { return (v + kPageSize - 1) & ~(kPageSize - 1); }

uintptr_t g_last_load_bias = 0;

void crash_handler(int sig, siginfo_t* info, void* uctx) {
    auto* uc = static_cast<ucontext_t*>(uctx);
    uintptr_t eip = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EIP]);
    uintptr_t esp = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_ESP]);
    uintptr_t eax = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EAX]);
    uintptr_t ecx = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_ECX]);
    uintptr_t edx = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EDX]);
    uintptr_t fault = reinterpret_cast<uintptr_t>(info->si_addr);
    std::fprintf(stderr,
                 "\n[CRASH] sig=%d fault=%p eip=0x%08x (rel=0x%08x) esp=0x%08x eax=0x%08x ecx=0x%08x edx=0x%08x\n",
                 sig, reinterpret_cast<void*>(fault),
                 static_cast<unsigned>(eip),
                 static_cast<unsigned>(eip - g_last_load_bias),
                 static_cast<unsigned>(esp),
                 static_cast<unsigned>(eax),
                 static_cast<unsigned>(ecx),
                 static_cast<unsigned>(edx));
    if (eax > 0x10000) {
        const auto* words = reinterpret_cast<const uint32_t*>(eax);
        std::fprintf(stderr, "[CRASH] *eax = %08x %08x %08x %08x %08x %08x\n",
                     words[0], words[1], words[2], words[3], words[4], words[5]);
        if (words[3] > 0x10000) {
            const auto* sw = reinterpret_cast<const uint32_t*>(words[3]);
            std::fprintf(stderr, "[CRASH] *stream = %08x %08x %08x %08x %08x %08x %08x %08x\n",
                         sw[0], sw[1], sw[2], sw[3], sw[4], sw[5], sw[6], sw[7]);
            if (sw[0] > 0x10000) {
                const auto* ms = reinterpret_cast<const uint32_t*>(sw[0]);
                std::fprintf(stderr, "[CRASH] *memstream = %08x %08x %08x %08x\n",
                             ms[0], ms[1], ms[2], ms[3]);
                if (ms[0] > 0x10000) {
                    const auto* b = reinterpret_cast<const uint8_t*>(ms[0]);
                    std::fprintf(stderr, "[CRASH] buf[0..15] = %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                                 b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
                }
            }
        }
    }
    std::fflush(stderr);
    _exit(128 + sig);
}

void install_crash_handler() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    struct sigaction sa{};
    sa.sa_sigaction = crash_handler;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
}

} // namespace

ElfLoader::~ElfLoader() {
    unload();
}

void ElfLoader::unload() {
    for (auto it = fini_funcs_.rbegin(); it != fini_funcs_.rend(); ++it) {
        if (*it) (*it)();
    }
    fini_funcs_.clear();
    exports_.clear();

    if (mapped_base_) {
        munmap(mapped_base_, mapped_size_);
        mapped_base_ = nullptr;
        mapped_size_ = 0;
        load_bias_ = 0;
    }
}

bool ElfLoader::load_from_memory(const uint8_t* data, size_t size, SymbolResolver resolver, void* user_data) {
    unload();

    if (size < sizeof(Elf32_Ehdr)) {
        std::fprintf(stderr, "[ElfLoader] Buffer too small for ELF32 header\n");
        return false;
    }

    const auto* ehdr = reinterpret_cast<const Elf32_Ehdr*>(data);
    if (std::memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0 ||
        ehdr->e_ident[EI_CLASS] != ELFCLASS32 ||
        ehdr->e_machine != EM_386 ||
        ehdr->e_type != ET_DYN) {
        std::fprintf(stderr, "[ElfLoader] Unsupported ELF (expected 32-bit x86 ET_DYN)\n");
        return false;
    }

    const auto* phdrs = reinterpret_cast<const Elf32_Phdr*>(data + ehdr->e_phoff);
    uintptr_t min_vaddr = UINTPTR_MAX;
    uintptr_t max_vaddr = 0;
    const Elf32_Phdr* dyn_phdr = nullptr;

    for (uint16_t i = 0; i < ehdr->e_phnum; ++i) {
        if (phdrs[i].p_type == PT_LOAD) {
            min_vaddr = std::min<uintptr_t>(min_vaddr, phdrs[i].p_vaddr);
            max_vaddr = std::max<uintptr_t>(max_vaddr, phdrs[i].p_vaddr + phdrs[i].p_memsz);
        } else if (phdrs[i].p_type == PT_DYNAMIC) {
            dyn_phdr = &phdrs[i];
        }
    }
    if (min_vaddr >= max_vaddr || !dyn_phdr) {
        std::fprintf(stderr, "[ElfLoader] Missing PT_LOAD or PT_DYNAMIC\n");
        return false;
    }

    min_vaddr = page_floor(min_vaddr);
    max_vaddr = page_ceil(max_vaddr);
    mapped_size_ = max_vaddr - min_vaddr;

    mapped_base_ = mmap(nullptr, mapped_size_, PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped_base_ == MAP_FAILED) {
        mapped_base_ = nullptr;
        std::perror("[ElfLoader] mmap failed");
        return false;
    }
    load_bias_ = reinterpret_cast<uintptr_t>(mapped_base_) - min_vaddr;
    g_last_load_bias = load_bias_;
    install_crash_handler();

    // Copy PT_LOAD segments
    for (uint16_t i = 0; i < ehdr->e_phnum; ++i) {
        if (phdrs[i].p_type != PT_LOAD) continue;
        void* dst = reinterpret_cast<void*>(load_bias_ + phdrs[i].p_vaddr);
        if (phdrs[i].p_filesz > 0) {
            std::memcpy(dst, data + phdrs[i].p_offset, phdrs[i].p_filesz);
        }
        if (phdrs[i].p_memsz > phdrs[i].p_filesz) {
            std::memset(static_cast<uint8_t*>(dst) + phdrs[i].p_filesz, 0,
                        phdrs[i].p_memsz - phdrs[i].p_filesz);
        }
    }

    // Parse PT_DYNAMIC
    const Elf32_Sym* symtab = nullptr;
    const char* strtab = nullptr;
    const Elf32_Rel* rel = nullptr;
    size_t rel_sz = 0;
    const Elf32_Rel* jmprel = nullptr;
    size_t jmprel_sz = 0;
    const uint32_t* sysv_hash = nullptr;
    const uint32_t* gnu_hash = nullptr;
    uintptr_t init_fn = 0;
    const uintptr_t* init_array = nullptr;
    size_t init_array_sz = 0;
    uintptr_t fini_fn = 0;
    const uintptr_t* fini_array = nullptr;
    size_t fini_array_sz = 0;

    const auto* dyn = reinterpret_cast<const Elf32_Dyn*>(load_bias_ + dyn_phdr->p_vaddr);
    for (; dyn->d_tag != DT_NULL; ++dyn) {
        switch (dyn->d_tag) {
            case DT_SYMTAB: symtab = reinterpret_cast<const Elf32_Sym*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_STRTAB: strtab = reinterpret_cast<const char*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_REL: rel = reinterpret_cast<const Elf32_Rel*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_RELSZ: rel_sz = dyn->d_un.d_val; break;
            case DT_JMPREL: jmprel = reinterpret_cast<const Elf32_Rel*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_PLTRELSZ: jmprel_sz = dyn->d_un.d_val; break;
            case DT_HASH: sysv_hash = reinterpret_cast<const uint32_t*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_GNU_HASH: gnu_hash = reinterpret_cast<const uint32_t*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_INIT: init_fn = load_bias_ + dyn->d_un.d_ptr; break;
            case DT_INIT_ARRAY: init_array = reinterpret_cast<const uintptr_t*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_INIT_ARRAYSZ: init_array_sz = dyn->d_un.d_val; break;
            case DT_FINI: fini_fn = load_bias_ + dyn->d_un.d_ptr; break;
            case DT_FINI_ARRAY: fini_array = reinterpret_cast<const uintptr_t*>(load_bias_ + dyn->d_un.d_ptr); break;
            case DT_FINI_ARRAYSZ: fini_array_sz = dyn->d_un.d_val; break;
            default: break;
        }
    }

    if (!symtab || !strtab) {
        std::fprintf(stderr, "[ElfLoader] Missing DT_SYMTAB or DT_STRTAB\n");
        return false;
    }

    // Determine number of dynamic symbols
    size_t sym_count = 0;
    if (sysv_hash) {
        sym_count = sysv_hash[1]; // nchain
    } else if (gnu_hash) {
        uint32_t nbuckets = gnu_hash[0];
        uint32_t symoffset = gnu_hash[1];
        uint32_t bloom_size = gnu_hash[2];
        const uint32_t* buckets = gnu_hash + 4 + bloom_size;
        const uint32_t* chain = buckets + nbuckets;
        uint32_t max_sym = symoffset;
        for (uint32_t i = 0; i < nbuckets; ++i) {
            if (buckets[i] > max_sym) max_sym = buckets[i];
        }
        if (max_sym >= symoffset) {
            while ((chain[max_sym - symoffset] & 1u) == 0) {
                ++max_sym;
            }
            sym_count = max_sym + 1;
        }
    }

    // Index all defined exported symbols
    for (size_t i = 1; i < sym_count; ++i) {
        const Elf32_Sym& s = symtab[i];
        if (s.st_shndx != SHN_UNDEF && s.st_name != 0) {
            const char* name = strtab + s.st_name;
            exports_[name] = reinterpret_cast<void*>(load_bias_ + s.st_value);
        }
    }

    // Helper to resolve a symbol index
    int unresolved_count = 0;
    auto resolve_sym = [&](uint32_t sym_idx) -> uintptr_t {
        if (sym_idx == 0) return 0;
        const Elf32_Sym& s = symtab[sym_idx];
        const char* name = strtab + s.st_name;
        if (s.st_shndx != SHN_UNDEF) {
            return load_bias_ + s.st_value;
        }
        if (resolver) {
            if (void* p = resolver(name, user_data)) {
                return reinterpret_cast<uintptr_t>(p);
            }
        }
        // Check self exports as fallback
        auto it = exports_.find(name);
        if (it != exports_.end()) {
            return reinterpret_cast<uintptr_t>(it->second);
        }
        if (ELF32_ST_BIND(s.st_info) == STB_WEAK) {
            return 0;
        }
        std::fprintf(stderr, "[ElfLoader] UNRESOLVED SYMBOL: %s\n", name);
        ++unresolved_count;
        return 0;
    };

    auto apply_rels = [&](const Elf32_Rel* table, size_t byte_size) {
        if (!table || byte_size == 0) return;
        size_t count = byte_size / sizeof(Elf32_Rel);
        for (size_t i = 0; i < count; ++i) {
            uint32_t type = ELF32_R_TYPE(table[i].r_info);
            uint32_t sym = ELF32_R_SYM(table[i].r_info);
            auto* loc = reinterpret_cast<uint32_t*>(load_bias_ + table[i].r_offset);

            switch (type) {
                case R_386_NONE:
                    break;
                case R_386_RELATIVE:
                    *loc += static_cast<uint32_t>(load_bias_);
                    break;
                case R_386_GLOB_DAT:
                case R_386_JMP_SLOT:
                    *loc = static_cast<uint32_t>(resolve_sym(sym));
                    break;
                case R_386_32:
                    *loc += static_cast<uint32_t>(resolve_sym(sym));
                    break;
                case R_386_PC32:
                    *loc += static_cast<uint32_t>(resolve_sym(sym) - reinterpret_cast<uintptr_t>(loc));
                    break;
                case R_386_COPY: {
                    uintptr_t src = resolve_sym(sym);
                    if (src && symtab[sym].st_size > 0) {
                        std::memcpy(loc, reinterpret_cast<void*>(src), symtab[sym].st_size);
                    }
                    break;
                }
                default:
                    std::fprintf(stderr, "[ElfLoader] Unhandled x86 reloc type %u\n", type);
                    break;
            }
        }
    };

    apply_rels(rel, rel_sz);
    apply_rels(jmprel, jmprel_sz);

    if (unresolved_count > 0) {
        std::fprintf(stderr, "[ElfLoader] Aborting: %d unresolved symbols\n", unresolved_count);
        return false;
    }

    // Record fini functions
    if (fini_fn) fini_funcs_.push_back(reinterpret_cast<void (*)()>(fini_fn));
    if (fini_array && fini_array_sz) {
        size_t n = fini_array_sz / sizeof(uintptr_t);
        for (size_t i = 0; i < n; ++i) {
            if (fini_array[i] && fini_array[i] != static_cast<uintptr_t>(-1)) {
                fini_funcs_.push_back(reinterpret_cast<void (*)()>(fini_array[i]));
            }
        }
    }

    // Run DT_INIT and DT_INIT_ARRAY constructors
    if (init_fn) {
        reinterpret_cast<void (*)()>(init_fn)();
    }
    if (init_array && init_array_sz) {
        size_t n = init_array_sz / sizeof(uintptr_t);
        for (size_t i = 0; i < n; ++i) {
            uintptr_t fn = init_array[i];
            if (fn && fn != static_cast<uintptr_t>(-1)) {
                reinterpret_cast<void (*)()>(fn)();
            }
        }
    }

    std::fprintf(stderr, "[ElfLoader] Loaded ELF at %p (%zu bytes, %zu exports)\n",
                 mapped_base_, mapped_size_, exports_.size());
    return true;
}

void* ElfLoader::find_symbol(const char* name) const {
    auto it = exports_.find(name);
    return (it != exports_.end()) ? it->second : nullptr;
}

bool ElfLoader::patch_return_void(const char* symbol_name) {
    void* addr = find_symbol(symbol_name);
    if (!addr) {
        std::fprintf(stderr, "[ElfLoader] Hook target not found: %s\n", symbol_name);
        return false;
    }
    uintptr_t page = page_floor(reinterpret_cast<uintptr_t>(addr));
    mprotect(reinterpret_cast<void*>(page), kPageSize, PROT_READ | PROT_WRITE | PROT_EXEC);
    *static_cast<uint8_t*>(addr) = 0xC3; // x86 `ret`
    std::fprintf(stderr, "[ElfLoader] Patched %s (%p) -> ret\n", symbol_name, addr);
    return true;
}

bool ElfLoader::patch_return_int(const char* symbol_name, int32_t value) {
    void* addr = find_symbol(symbol_name);
    if (!addr) {
        std::fprintf(stderr, "[ElfLoader] Hook target not found: %s\n", symbol_name);
        return false;
    }
    uintptr_t page = page_floor(reinterpret_cast<uintptr_t>(addr));
    mprotect(reinterpret_cast<void*>(page), kPageSize, PROT_READ | PROT_WRITE | PROT_EXEC);
    auto* p = static_cast<uint8_t*>(addr);
    p[0] = 0xB8; // mov eax, imm32
    std::memcpy(p + 1, &value, 4);
    p[5] = 0xC3; // ret
    std::fprintf(stderr, "[ElfLoader] Patched %s (%p) -> return %d\n", symbol_name, addr, value);
    return true;
}

} // namespace zen
