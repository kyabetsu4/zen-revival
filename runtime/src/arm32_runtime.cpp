#include "zen/arm32_runtime.h"
#include "zen/gles1_bridge.h"

#ifdef __ANDROID__
#include <GLES2/gl2.h>
#else
#include <GL/gl.h>
#endif
#include <unicorn/unicorn.h>

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <elf.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace zen {

namespace {

constexpr uint32_t kElfBase   = 0x00100000u;
constexpr uint32_t kElfSize   = 16u * 1024u * 1024u;
constexpr uint32_t kHeapBase  = 0x10000000u;
constexpr uint32_t kHeapSize  = 64u * 1024u * 1024u;
constexpr uint32_t kStackBase = 0x20000000u;
constexpr uint32_t kStackSize = 2u * 1024u * 1024u;
constexpr uint32_t kJniBase   = 0x30000000u;
constexpr uint32_t kJniSize   = 1u * 1024u * 1024u;
constexpr uint32_t kTrampBase = 0xF0000000u;
constexpr uint32_t kTrampSize = 1u * 1024u * 1024u;
constexpr uint32_t kSentinel  = 0xF00FF000u;

constexpr uint32_t kArmBxLr = 0xE12FFF1Eu;

// File handle pseudo-pointers inside guest address space
constexpr uint32_t kFileHandleBase = 0x300C0000u;

struct GuestBlockHeader {
    uint32_t size;
    uint32_t is_free;
    uint32_t next_free;
    uint32_t magic;
};
constexpr uint32_t kBlockMagic = 0x5A454E31u;

inline float bits_to_float(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

inline double pair_to_double(uint32_t lo, uint32_t hi) {
    uint64_t u = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

inline void double_to_pair(double d, uint32_t& lo, uint32_t& hi) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    lo = static_cast<uint32_t>(u & 0xFFFFFFFFu);
    hi = static_cast<uint32_t>(u >> 32);
}

inline float fixed_to_float(int32_t x) {
    return static_cast<float>(x) / 65536.0f;
}

// Simple ARM32 guest printf/vsprintf formatter (reads format string & args from guest memory)
int guest_vsnprintf(const Arm32Runtime& rt, char* out, size_t out_sz, const char* fmt,
                    const std::function<uint32_t(int)>& get_arg) {
    if (!out || out_sz == 0 || !fmt) return 0;
    size_t pos = 0;
    int arg_idx = 0;
    auto push_ch = [&](char c) {
        if (pos + 1 < out_sz) out[pos++] = c;
    };
    auto push_str = [&](const char* s) {
        if (!s) s = "(null)";
        while (*s && pos + 1 < out_sz) out[pos++] = *s++;
    };

    for (const char* p = fmt; *p; ++p) {
        if (*p != '%') {
            push_ch(*p);
            continue;
        }
        ++p;
        if (*p == '%') {
            push_ch('%');
            continue;
        }
        // Skip flags, width, precision, length modifiers
        char spec_buf[32];
        size_t si = 0;
        spec_buf[si++] = '%';
        while (*p && (std::strchr("-+ #0123456789.*hlL", *p) != nullptr) && si + 2 < sizeof(spec_buf)) {
            if (*p == '*') {
                int w = static_cast<int>(get_arg(arg_idx++));
                si += static_cast<size_t>(std::snprintf(spec_buf + si, sizeof(spec_buf) - si, "%d", w));
                ++p;
            } else {
                spec_buf[si++] = *p++;
            }
        }
        if (!*p) break;
        char conv = *p;
        spec_buf[si++] = conv;
        spec_buf[si] = '\0';

        char tmp[128];
        switch (conv) {
            case 's': {
                uint32_t addr = get_arg(arg_idx++);
                const char* s = static_cast<const char*>(rt.guest_to_host(addr));
                push_str(s ? s : "(null)");
                break;
            }
            case 'd':
            case 'i': {
                int32_t v = static_cast<int32_t>(get_arg(arg_idx++));
                std::snprintf(tmp, sizeof(tmp), spec_buf, v);
                push_str(tmp);
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o':
            case 'p': {
                uint32_t v = get_arg(arg_idx++);
                std::snprintf(tmp, sizeof(tmp), spec_buf, v);
                push_str(tmp);
                break;
            }
            case 'c': {
                char c = static_cast<char>(get_arg(arg_idx++));
                push_ch(c);
                break;
            }
            case 'f':
            case 'F':
            case 'g':
            case 'G':
            case 'e':
            case 'E': {
                if (arg_idx & 1) ++arg_idx; // AAPCS 8-byte alignment for double
                uint32_t lo = get_arg(arg_idx++);
                uint32_t hi = get_arg(arg_idx++);
                std::snprintf(tmp, sizeof(tmp), spec_buf, pair_to_double(lo, hi));
                push_str(tmp);
                break;
            }
            default:
                push_ch(conv);
                break;
        }
    }
    out[pos] = '\0';
    return static_cast<int>(pos);
}

std::vector<char> parse_jni_param_types(const std::string& sig) {
    std::vector<char> types;
    size_t i = sig.find('(');
    if (i == std::string::npos) return types;
    ++i;
    while (i < sig.size() && sig[i] != ')') {
        char c = sig[i];
        if (c == 'L') {
            types.push_back('L');
            size_t semi = sig.find(';', i);
            if (semi == std::string::npos) break;
            i = semi + 1;
        } else if (c == '[') {
            types.push_back('[');
            while (i < sig.size() && sig[i] == '[') ++i;
            if (i < sig.size() && sig[i] == 'L') {
                size_t semi = sig.find(';', i);
                if (semi == std::string::npos) break;
                i = semi + 1;
            } else {
                ++i;
            }
        } else {
            types.push_back(c);
            ++i;
        }
    }
    return types;
}

// Android 32-bit ARM Bionic `struct stat` (96 bytes)
struct BionicArmStat {
    uint64_t st_dev;
    uint8_t __pad0[4];
    uint32_t __st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    uint8_t __pad3[4];
    int64_t st_size;
    uint32_t st_blksize;
    uint64_t st_blocks;
    uint32_t bionic_atime;
    uint32_t bionic_atime_nsec;
    uint32_t bionic_mtime;
    uint32_t bionic_mtime_nsec;
    uint32_t bionic_ctime;
    uint32_t bionic_ctime_nsec;
    uint64_t st_ino;
} __attribute__((packed));

} // namespace

Arm32Runtime::~Arm32Runtime() {
    shutdown();
}

void Arm32Runtime::shutdown() {
    for (FILE* f : files_) {
        if (f) std::fclose(f);
    }
    files_.clear();

    if (uc_) {
        uc_close(uc_);
        uc_ = nullptr;
    }

    auto unmap_reg = [](Region& r) {
        if (r.host_ptr) {
            munmap(r.host_ptr, r.size);
            r.host_ptr = nullptr;
        }
        r.guest_base = 0;
        r.size = 0;
    };
    unmap_reg(elf_region_);
    unmap_reg(heap_region_);
    unmap_reg(stack_region_);
    unmap_reg(jni_region_);
    unmap_reg(tramp_region_);

    exports_.clear();
    trampolines_.clear();
    import_cache_.clear();
    jni_objects_.clear();
    jni_classes_.clear();
    jni_handlers_.clear();
    jni_methods_.clear();
    jni_method_cache_.clear();
}

bool Arm32Runtime::init(const std::string& save_dir) {
    shutdown();
    save_dir_ = save_dir;

    uc_err err = uc_open(UC_ARCH_ARM, UC_MODE_ARM, &uc_);
    if (err != UC_ERR_OK) {
        std::fprintf(stderr, "[Arm32Runtime] uc_open failed: %s\n", uc_strerror(err));
        return false;
    }

    // Enable VFP/NEON coprocessors (CP10/CP11) for ARMv7 floating point
    uint32_t fpexc = 0x40000000u;
    uc_reg_write(uc_, UC_ARM_REG_FPEXC, &fpexc);

    auto map_arena = [&](Region& r, uint32_t base, uint32_t sz, uint32_t perms) -> bool {
        void* p = mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return false;
        std::memset(p, 0, sz);
        uc_err e = uc_mem_map_ptr(uc_, base, sz, perms, p);
        if (e != UC_ERR_OK) {
            munmap(p, sz);
            std::fprintf(stderr, "[Arm32Runtime] uc_mem_map_ptr(0x%08x, %u) failed: %s\n", base, sz, uc_strerror(e));
            return false;
        }
        r.guest_base = base;
        r.size = sz;
        r.host_ptr = static_cast<uint8_t*>(p);
        return true;
    };

    if (!map_arena(elf_region_, kElfBase, kElfSize, UC_PROT_ALL) ||
        !map_arena(heap_region_, kHeapBase, kHeapSize, UC_PROT_READ | UC_PROT_WRITE) ||
        !map_arena(stack_region_, kStackBase, kStackSize, UC_PROT_READ | UC_PROT_WRITE) ||
        !map_arena(jni_region_, kJniBase, kJniSize, UC_PROT_READ | UC_PROT_WRITE) ||
        !map_arena(tramp_region_, kTrampBase, kTrampSize, UC_PROT_READ | UC_PROT_EXEC)) {
        shutdown();
        return false;
    }

    // Fill trampoline region with ARM `BX LR` (0xE12FFF1E)
    auto* tramp_words = reinterpret_cast<uint32_t*>(tramp_region_.host_ptr);
    for (uint32_t i = 0; i < kTrampSize / 4; ++i) {
        tramp_words[i] = kArmBxLr;
    }

    // Install single code hook on trampoline page
    uc_hook h{};
    err = uc_hook_add(uc_, &h, UC_HOOK_CODE, reinterpret_cast<void*>(&Arm32Runtime::uc_trampoline_hook),
                      this, kTrampBase, kSentinel - 4);
    if (err != UC_ERR_OK) {
        std::fprintf(stderr, "[Arm32Runtime] uc_hook_add failed: %s\n", uc_strerror(err));
        shutdown();
        return false;
    }

    heap_bump_ = kHeapBase + 16;
    stack_top_ = kStackBase + kStackSize - 4096;
    uc_reg_write(uc_, UC_ARM_REG_SP, &stack_top_);

    // Reserve globals in JNI region
    stack_chk_guard_addr_ = kJniBase + 0x100;
    errno_addr_ = kJniBase + 0x104;
    *static_cast<uint32_t*>(guest_to_host(stack_chk_guard_addr_)) = 0x5A3E7B19u;

    setup_jni_tables();
    return true;
}

void* Arm32Runtime::guest_to_host(uint32_t addr) const {
    if (addr == 0) return nullptr;
    auto check = [&](const Region& r) -> void* {
        if (r.host_ptr && addr >= r.guest_base && addr < r.guest_base + r.size) {
            return r.host_ptr + (addr - r.guest_base);
        }
        return nullptr;
    };
    if (void* p = check(heap_region_)) return p;
    if (void* p = check(elf_region_)) return p;
    if (void* p = check(stack_region_)) return p;
    if (void* p = check(jni_region_)) return p;
    if (void* p = check(tramp_region_)) return p;
    return nullptr;
}

uint32_t Arm32Runtime::guest_malloc(uint32_t size) {
    if (size == 0) size = 16;
    size = (size + 15u) & ~15u;
    uint32_t total = static_cast<uint32_t>(sizeof(GuestBlockHeader)) + size;
    if (heap_bump_ + total > kHeapBase + kHeapSize) {
        std::fprintf(stderr, "[Arm32Runtime] Out of guest heap (requested %u bytes)\n", size);
        return 0;
    }
    uint32_t hdr_addr = heap_bump_;
    heap_bump_ += total;
    auto* hdr = static_cast<GuestBlockHeader*>(guest_to_host(hdr_addr));
    hdr->size = size;
    hdr->is_free = 0;
    hdr->next_free = 0;
    hdr->magic = kBlockMagic;
    return hdr_addr + static_cast<uint32_t>(sizeof(GuestBlockHeader));
}

void Arm32Runtime::guest_free(uint32_t addr) {
    if (addr < kHeapBase + sizeof(GuestBlockHeader) || addr >= kHeapBase + kHeapSize) return;
    auto* hdr = static_cast<GuestBlockHeader*>(guest_to_host(addr - sizeof(GuestBlockHeader)));
    if (hdr && hdr->magic == kBlockMagic) {
        hdr->is_free = 1;
    }
}

uint32_t Arm32Runtime::reg_read(int reg_id) const {
    uint32_t v = 0;
    uc_reg_read(uc_, reg_id, &v);
    return v;
}

void Arm32Runtime::reg_write(int reg_id, uint32_t val) {
    uc_reg_write(uc_, reg_id, &val);
}

uint32_t Arm32Runtime::stack_arg(int index) const {
    uint32_t sp = reg_read(UC_ARM_REG_SP);
    auto* p = static_cast<const uint32_t*>(guest_to_host(sp + static_cast<uint32_t>(index) * 4u));
    return p ? *p : 0;
}

uint32_t Arm32Runtime::alloc_trampoline(const std::string& /*name*/, TrampolineHandler handler) {
    uint32_t idx = static_cast<uint32_t>(trampolines_.size());
    trampolines_.push_back(std::move(handler));
    return kTrampBase + idx * 4u;
}

void Arm32Runtime::uc_trampoline_hook(uc_engine* /*uc*/, uint64_t address, uint32_t /*size*/, void* user_data) {
    auto* self = static_cast<Arm32Runtime*>(user_data);
    self->handle_trampoline(static_cast<uint32_t>(address));
}

void Arm32Runtime::handle_trampoline(uint32_t addr) {
    uint32_t idx = (addr - kTrampBase) / 4u;
    if (idx < trampolines_.size() && trampolines_[idx]) {
        trampolines_[idx](*this);
    }
}

uint32_t Arm32Runtime::call(uint32_t func_addr,
                            uint32_t a0, uint32_t a1,
                            uint32_t a2, uint32_t a3,
                            uint32_t a4, uint32_t a5) {
    if (!uc_ || func_addr == 0) return 0;

    uint32_t saved_sp = reg_read(UC_ARM_REG_SP);
    uint32_t sp = (saved_sp - 16u) & ~7u;
    if (auto* st = static_cast<uint32_t*>(guest_to_host(sp))) {
        st[0] = a4;
        st[1] = a5;
    }

    reg_write(UC_ARM_REG_SP, sp);
    reg_write(UC_ARM_REG_R0, a0);
    reg_write(UC_ARM_REG_R1, a1);
    reg_write(UC_ARM_REG_R2, a2);
    reg_write(UC_ARM_REG_R3, a3);
    reg_write(UC_ARM_REG_LR, kSentinel);

    uc_err err = uc_emu_start(uc_, func_addr, kSentinel, 0, 0);
    if (err != UC_ERR_OK) {
        uint32_t pc = reg_read(UC_ARM_REG_PC);
        uint32_t lr = reg_read(UC_ARM_REG_LR);
        uint32_t sp_cur = reg_read(UC_ARM_REG_SP);
        uint32_t r0 = reg_read(UC_ARM_REG_R0);
        uint32_t r1 = reg_read(UC_ARM_REG_R1);
        uint32_t r2 = reg_read(UC_ARM_REG_R2);
        uint32_t r3 = reg_read(UC_ARM_REG_R3);
        std::fprintf(stderr,
                     "[Arm32Runtime] uc_emu_start(0x%08x) error: %s (PC=0x%08x rel=0x%08x LR=0x%08x SP=0x%08x R0=0x%08x R1=0x%08x R2=0x%08x R3=0x%08x)\n",
                     func_addr, uc_strerror(err), pc, pc - elf_load_bias_, lr, sp_cur, r0, r1, r2, r3);
    }

    uint32_t ret = reg_read(UC_ARM_REG_R0);
    reg_write(UC_ARM_REG_SP, saved_sp);
    return ret;
}

void Arm32Runtime::setup_jni_tables() {
    // JNIEnv vtable at kJniBase + 0x1000 (236 slots)
    const uint32_t env_vtable_addr = kJniBase + 0x1000u;
    jni_env_ptr_addr_ = kJniBase + 0x0200u;
    *static_cast<uint32_t*>(guest_to_host(jni_env_ptr_addr_)) = env_vtable_addr;

    // JavaVM vtable at kJniBase + 0x1800 (8 slots)
    const uint32_t vm_vtable_addr = kJniBase + 0x1800u;
    java_vm_ptr_addr_ = kJniBase + 0x0204u;
    *static_cast<uint32_t*>(guest_to_host(java_vm_ptr_addr_)) = vm_vtable_addr;

    auto* env_slots = static_cast<uint32_t*>(guest_to_host(env_vtable_addr));
    uint32_t stub = alloc_trampoline("jni_stub", [](Arm32Runtime& rt) {
        rt.reg_write(UC_ARM_REG_R0, 0);
    });
    for (int i = 0; i < 236; ++i) {
        env_slots[i] = alloc_trampoline("jni_unimpl", [i](Arm32Runtime& rt) {
            static bool warned[236] = {};
            if (!warned[i]) {
                warned[i] = true;
                std::fprintf(stderr, "[Arm32JNI] Unimplemented JNIEnv slot %d called (LR=0x%08x)\n",
                             i, rt.reg_read(UC_ARM_REG_LR));
            }
            rt.reg_write(UC_ARM_REG_R0, 0);
        });
    }

    env_slots[4] = alloc_trampoline("GetVersion", [](Arm32Runtime& rt) {
        rt.reg_write(UC_ARM_REG_R0, 0x00010006u);
    });
    env_slots[6] = alloc_trampoline("FindClass", [](Arm32Runtime& rt) {
        const char* name = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
        rt.reg_write(UC_ARM_REG_R0, rt.jni_find_class(name ? name : ""));
    });
    env_slots[21] = alloc_trampoline("NewGlobalRef", [](Arm32Runtime& rt) {
        rt.reg_write(UC_ARM_REG_R0, rt.reg_read(UC_ARM_REG_R1));
    });
    env_slots[22] = stub; // DeleteGlobalRef
    env_slots[23] = stub; // DeleteLocalRef
    env_slots[31] = alloc_trampoline("GetObjectClass", [](Arm32Runtime& rt) {
        rt.reg_write(UC_ARM_REG_R0, rt.reg_read(UC_ARM_REG_R1));
    });

    auto get_mid = alloc_trampoline("GetMethodID", [](Arm32Runtime& rt) {
        uint32_t cls_id = rt.reg_read(UC_ARM_REG_R1);
        const char* name = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R2)));
        const char* sig = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R3)));
        std::string cls_name;
        if (cls_id >= 1 && cls_id <= rt.jni_objects_.size()) {
            cls_name = rt.jni_objects_[cls_id - 1].str_val;
        }
        std::string key = cls_name + "::" + (name ? name : "") + "::" + (sig ? sig : "");
        auto it = rt.jni_method_cache_.find(key);
        if (it != rt.jni_method_cache_.end()) {
            rt.reg_write(UC_ARM_REG_R0, it->second);
            return;
        }
        JniMethod m;
        m.class_name = cls_name;
        m.method_name = name ? name : "";
        m.signature = sig ? sig : "";
        m.param_types = parse_jni_param_types(m.signature);
        auto h = rt.jni_handlers_.find(key);
        if (h != rt.jni_handlers_.end()) {
            m.cb = h->second;
        } else {
            std::fprintf(stderr, "[Arm32JNI] Unregistered method (will stub): %s\n", key.c_str());
        }
        rt.jni_methods_.push_back(std::move(m));
        uint32_t mid = static_cast<uint32_t>(rt.jni_methods_.size());
        rt.jni_method_cache_[key] = mid;
        rt.reg_write(UC_ARM_REG_R0, mid);
    });
    env_slots[33] = get_mid;
    env_slots[113] = get_mid;

    auto call_method = alloc_trampoline("CallMethod", [](Arm32Runtime& rt) {
        uint32_t mid = rt.reg_read(UC_ARM_REG_R2);
        if (mid == 0 || mid > rt.jni_methods_.size()) {
            rt.reg_write(UC_ARM_REG_R0, 0);
            return;
        }
        const JniMethod& m = rt.jni_methods_[mid - 1];
        std::vector<uint32_t> args;
        args.reserve(m.param_types.size());
        for (size_t i = 0; i < m.param_types.size(); ++i) {
            if (i == 0) args.push_back(rt.reg_read(UC_ARM_REG_R3));
            else args.push_back(rt.stack_arg(static_cast<int>(i - 1)));
        }
        uint32_t res = m.cb ? m.cb(rt, args) : 0;
        rt.reg_write(UC_ARM_REG_R0, res);
    });

    auto call_method_v = alloc_trampoline("CallMethodV", [](Arm32Runtime& rt) {
        uint32_t mid = rt.reg_read(UC_ARM_REG_R2);
        uint32_t va_ptr = rt.reg_read(UC_ARM_REG_R3);
        if (mid == 0 || mid > rt.jni_methods_.size()) {
            rt.reg_write(UC_ARM_REG_R0, 0);
            return;
        }
        const JniMethod& m = rt.jni_methods_[mid - 1];
        const auto* va = static_cast<const uint32_t*>(rt.guest_to_host(va_ptr));
        std::vector<uint32_t> args;
        for (size_t i = 0; i < m.param_types.size(); ++i) {
            args.push_back(va ? va[i] : 0);
        }
        uint32_t res = m.cb ? m.cb(rt, args) : 0;
        rt.reg_write(UC_ARM_REG_R0, res);
    });

    for (int base : {34, 114}) {
        for (int t = 0; t < 10; ++t) {
            env_slots[base + t * 3 + 0] = call_method;
            env_slots[base + t * 3 + 1] = call_method_v;
            env_slots[base + t * 3 + 2] = call_method_v;
        }
    }

    // String & Array JNI methods
    env_slots[164] = alloc_trampoline("GetStringLength", [](Arm32Runtime& rt) {
        uint32_t id = rt.reg_read(UC_ARM_REG_R1);
        uint32_t len = (id >= 1 && id <= rt.jni_objects_.size()) ? static_cast<uint32_t>(rt.jni_objects_[id - 1].str_val.size()) : 0;
        rt.reg_write(UC_ARM_REG_R0, len);
    });
    env_slots[167] = alloc_trampoline("NewStringUTF", [](Arm32Runtime& rt) {
        const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
        rt.reg_write(UC_ARM_REG_R0, rt.jni_new_string_utf(s ? s : ""));
    });
    env_slots[168] = env_slots[164]; // GetStringUTFLength
    env_slots[169] = alloc_trampoline("GetStringUTFChars", [](Arm32Runtime& rt) {
        uint32_t id = rt.reg_read(UC_ARM_REG_R1);
        uint32_t is_copy = rt.reg_read(UC_ARM_REG_R2);
        if (auto* ic = static_cast<uint8_t*>(rt.guest_to_host(is_copy))) *ic = 0;
        uint32_t addr = (id >= 1 && id <= rt.jni_objects_.size()) ? rt.jni_objects_[id - 1].data_addr : 0;
        rt.reg_write(UC_ARM_REG_R0, addr);
    });
    env_slots[170] = stub; // ReleaseStringUTFChars

    env_slots[171] = alloc_trampoline("GetArrayLength", [](Arm32Runtime& rt) {
        uint32_t arr = rt.reg_read(UC_ARM_REG_R1);
        uint32_t len = 0;
        if (arr >= kHeapBase && arr < kHeapBase + kHeapSize) {
            if (auto* hdr = static_cast<const uint32_t*>(rt.guest_to_host(arr))) len = hdr[2];
        } else if (arr >= 1 && arr <= rt.jni_objects_.size()) {
            len = rt.jni_objects_[arr - 1].data_len;
        }
        rt.reg_write(UC_ARM_REG_R0, len);
    });
    env_slots[176] = alloc_trampoline("NewByteArray", [](Arm32Runtime& rt) {
        uint32_t len = rt.reg_read(UC_ARM_REG_R1);
        std::vector<uint8_t> zeros(len, 0);
        rt.reg_write(UC_ARM_REG_R0, rt.jni_new_byte_array(zeros));
    });
    env_slots[184] = alloc_trampoline("GetByteArrayElements", [](Arm32Runtime& rt) {
        uint32_t arr = rt.reg_read(UC_ARM_REG_R1);
        uint32_t is_copy = rt.reg_read(UC_ARM_REG_R2);
        if (auto* ic = static_cast<uint8_t*>(rt.guest_to_host(is_copy))) *ic = 0;
        uint32_t addr = 0;
        if (arr >= kHeapBase && arr < kHeapBase + kHeapSize) {
            addr = arr + 16u;
        } else if (arr >= 1 && arr <= rt.jni_objects_.size()) {
            addr = rt.jni_objects_[arr - 1].data_addr;
        }
        rt.reg_write(UC_ARM_REG_R0, addr);
    });
    env_slots[192] = stub; // ReleaseByteArrayElements
    env_slots[200] = alloc_trampoline("GetByteArrayRegion", [](Arm32Runtime& rt) {
        uint32_t arr = rt.reg_read(UC_ARM_REG_R1);
        uint32_t start = rt.reg_read(UC_ARM_REG_R2);
        uint32_t len = rt.reg_read(UC_ARM_REG_R3);
        uint32_t dst_addr = rt.stack_arg(0);
        uint32_t data_addr = 0, data_len = 0;
        if (arr >= kHeapBase && arr < kHeapBase + kHeapSize) {
            if (auto* hdr = static_cast<const uint32_t*>(rt.guest_to_host(arr))) {
                data_len = hdr[2];
                data_addr = arr + 16u;
            }
        } else if (arr >= 1 && arr <= rt.jni_objects_.size()) {
            data_addr = rt.jni_objects_[arr - 1].data_addr;
            data_len = rt.jni_objects_[arr - 1].data_len;
        }
        void* src = rt.guest_to_host(data_addr + start);
        void* dst = rt.guest_to_host(dst_addr);
        if (src && dst && start + len <= data_len) {
            std::memcpy(dst, src, len);
        }
    });
    env_slots[208] = alloc_trampoline("SetByteArrayRegion", [](Arm32Runtime& rt) {
        uint32_t arr = rt.reg_read(UC_ARM_REG_R1);
        uint32_t start = rt.reg_read(UC_ARM_REG_R2);
        uint32_t len = rt.reg_read(UC_ARM_REG_R3);
        uint32_t src_addr = rt.stack_arg(0);
        uint32_t data_addr = 0, data_len = 0;
        if (arr >= kHeapBase && arr < kHeapBase + kHeapSize) {
            if (auto* hdr = static_cast<const uint32_t*>(rt.guest_to_host(arr))) {
                data_len = hdr[2];
                data_addr = arr + 16u;
            }
        } else if (arr >= 1 && arr <= rt.jni_objects_.size()) {
            data_addr = rt.jni_objects_[arr - 1].data_addr;
            data_len = rt.jni_objects_[arr - 1].data_len;
        }
        void* dst = rt.guest_to_host(data_addr + start);
        void* src = rt.guest_to_host(src_addr);
        if (src && dst && start + len <= data_len) {
            std::memcpy(dst, src, len);
        }
    });
    env_slots[219] = alloc_trampoline("GetJavaVM", [](Arm32Runtime& rt) {
        if (auto* out = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)))) {
            *out = rt.java_vm_ptr_addr_;
        }
        rt.reg_write(UC_ARM_REG_R0, 0);
    });

    // JavaVM vtable
    auto* vm_slots = static_cast<uint32_t*>(guest_to_host(vm_vtable_addr));
    for (int i = 0; i < 8; ++i) vm_slots[i] = stub;
    auto attach_fn = alloc_trampoline("AttachCurrentThread", [](Arm32Runtime& rt) {
        if (auto* out = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)))) {
            *out = rt.jni_env_ptr_addr_;
        }
        rt.reg_write(UC_ARM_REG_R0, 0);
    });
    vm_slots[4] = attach_fn; // AttachCurrentThread
    vm_slots[6] = attach_fn; // GetEnv
    vm_slots[7] = attach_fn; // AttachCurrentThreadAsDaemon
}

void Arm32Runtime::register_jni_method(const std::string& class_name,
                                       const std::string& method_name,
                                       const std::string& signature,
                                       JniCallback cb) {
    jni_handlers_[class_name + "::" + method_name + "::" + signature] = std::move(cb);
}

uint32_t Arm32Runtime::jni_find_class(const std::string& name) {
    auto it = jni_classes_.find(name);
    if (it != jni_classes_.end()) return it->second;
    JniObject obj;
    obj.kind = JniObject::Kind::Class;
    obj.str_val = name;
    jni_objects_.push_back(std::move(obj));
    uint32_t id = static_cast<uint32_t>(jni_objects_.size());
    jni_classes_[name] = id;
    return id;
}

uint32_t Arm32Runtime::jni_new_string_utf(const std::string& s) {
    JniObject obj;
    obj.kind = JniObject::Kind::String;
    obj.str_val = s;
    obj.data_len = static_cast<uint32_t>(s.size());
    obj.data_addr = guest_malloc(obj.data_len + 1);
    if (void* dst = guest_to_host(obj.data_addr)) {
        std::memcpy(dst, s.c_str(), obj.data_len + 1);
    }
    jni_objects_.push_back(std::move(obj));
    return static_cast<uint32_t>(jni_objects_.size());
}

std::string Arm32Runtime::jni_get_string_utf(uint32_t jstr) const {
    if (jstr >= 1 && jstr <= jni_objects_.size()) {
        return jni_objects_[jstr - 1].str_val;
    }
    return {};
}

uint32_t Arm32Runtime::jni_new_byte_array(const uint8_t* data, size_t len) {
    // Dalvik ArrayObject layout compatibility:
    // Early Android NDK games (Zenonia 1 & 2) read raw jbyteArray bytes directly at (char*)arr + 16!
    //   +0x00: clazz (0), +0x04: lock (0), +0x08: length, +0x0C: pad (0), +0x10: contents[len]
    uint32_t base_addr = guest_malloc(16u + static_cast<uint32_t>(len > 0 ? len : 1));
    if (auto* raw = static_cast<uint8_t*>(guest_to_host(base_addr))) {
        std::memset(raw, 0, 16);
        auto* hdr = reinterpret_cast<uint32_t*>(raw);
        hdr[2] = static_cast<uint32_t>(len);
        if (data && len > 0) {
            std::memcpy(raw + 16, data, len);
        }
    }
    return base_addr;
}

uint32_t Arm32Runtime::jni_new_byte_array(const std::vector<uint8_t>& data) {
    return jni_new_byte_array(data.data(), data.size());
}

uint32_t Arm32Runtime::resolve_import(const char* name) {
    if (!name) return 0;
    auto it = import_cache_.find(name);
    if (it != import_cache_.end()) return it->second;

    auto remap_path = [this](const char* p) -> std::string {
        if (!p) return {};
        std::string s(p);
        if (!save_dir_.empty() && s.rfind("/data/data/", 0) == 0) {
            auto slash = s.find_last_of('/');
            std::string fn = (slash != std::string::npos) ? s.substr(slash + 1) : s;
            return save_dir_ + "/" + fn;
        }
        return s;
    };

    auto reg = [&](TrampolineHandler h) -> uint32_t {
        uint32_t a = alloc_trampoline(name, std::move(h));
        import_cache_[name] = a;
        return a;
    };

    // Data globals
    if (std::strcmp(name, "__stack_chk_guard") == 0) return stack_chk_guard_addr_;

    // Android / C++ ABI
    if (std::strcmp(name, "__errno") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, rt.errno_addr_); });
    }
    if (std::strcmp(name, "__android_log_print") == 0) {
        return reg([](Arm32Runtime& rt) {
            static const bool verbose = (std::getenv("ZEN_VERBOSE_LOG") != nullptr);
            int prio = static_cast<int>(rt.reg_read(UC_ARM_REG_R0));
            if (!verbose && prio <= 4) { rt.reg_write(UC_ARM_REG_R0, 0); return; }
            const char* tag = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            const char* fmt = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R2)));
            char buf[512];
            guest_vsnprintf(rt, buf, sizeof(buf), fmt, [&](int i) {
                return (i == 0) ? rt.reg_read(UC_ARM_REG_R3) : rt.stack_arg(i - 1);
            });
            std::fprintf(stderr, "[Arm32Log/%d:%s] %s\n", prio, tag ? tag : "?", buf);
            rt.reg_write(UC_ARM_REG_R0, 0);
        });
    }
    if (std::strcmp(name, "__cxa_guard_acquire") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto* g = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            rt.reg_write(UC_ARM_REG_R0, (g && (*g & 1u) == 0) ? 1u : 0u);
        });
    }
    if (std::strcmp(name, "__cxa_guard_release") == 0) {
        return reg([](Arm32Runtime& rt) {
            if (auto* g = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)))) *g = 1u;
        });
    }
    if (std::strcmp(name, "__stack_chk_fail") == 0 || std::strcmp(name, "abort") == 0) {
        return reg([](Arm32Runtime&) { std::fprintf(stderr, "[Arm32Runtime] abort/__stack_chk_fail!\n"); });
    }
    if (std::strcmp(name, "__cxa_begin_cleanup") == 0 || std::strcmp(name, "__cxa_call_unexpected") == 0 ||
        std::strcmp(name, "__cxa_type_match") == 0 || std::strcmp(name, "__gnu_Unwind_Find_exidx") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, 0); });
    }

    // Memory
    if (std::strcmp(name, "malloc") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, rt.guest_malloc(rt.reg_read(UC_ARM_REG_R0))); });
    }
    if (std::strcmp(name, "free") == 0) {
        return reg([](Arm32Runtime& rt) { rt.guest_free(rt.reg_read(UC_ARM_REG_R0)); });
    }
    if (std::strcmp(name, "memcpy") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t dst_a = rt.reg_read(UC_ARM_REG_R0);
            void* dst = rt.guest_to_host(dst_a);
            void* src = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (dst && src && n) std::memcpy(dst, src, n);
            rt.reg_write(UC_ARM_REG_R0, dst_a);
        });
    }
    if (std::strcmp(name, "memmove") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t dst_a = rt.reg_read(UC_ARM_REG_R0);
            void* dst = rt.guest_to_host(dst_a);
            void* src = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (dst && src && n) std::memmove(dst, src, n);
            rt.reg_write(UC_ARM_REG_R0, dst_a);
        });
    }
    if (std::strcmp(name, "memset") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t dst_a = rt.reg_read(UC_ARM_REG_R0);
            void* dst = rt.guest_to_host(dst_a);
            int c = static_cast<int>(rt.reg_read(UC_ARM_REG_R1));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (dst && n) std::memset(dst, c, n);
            rt.reg_write(UC_ARM_REG_R0, dst_a);
        });
    }

    // Strings
    if (std::strcmp(name, "strlen") == 0) {
        return reg([](Arm32Runtime& rt) {
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            rt.reg_write(UC_ARM_REG_R0, s ? static_cast<uint32_t>(std::strlen(s)) : 0);
        });
    }
    if (std::strcmp(name, "strcpy") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t da = rt.reg_read(UC_ARM_REG_R0);
            char* d = static_cast<char*>(rt.guest_to_host(da));
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            if (d && s) std::strcpy(d, s);
            rt.reg_write(UC_ARM_REG_R0, da);
        });
    }
    if (std::strcmp(name, "strncpy") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t da = rt.reg_read(UC_ARM_REG_R0);
            char* d = static_cast<char*>(rt.guest_to_host(da));
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (d && s) std::strncpy(d, s, n);
            rt.reg_write(UC_ARM_REG_R0, da);
        });
    }
    if (std::strcmp(name, "strcat") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t da = rt.reg_read(UC_ARM_REG_R0);
            char* d = static_cast<char*>(rt.guest_to_host(da));
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            if (d && s) std::strcat(d, s);
            rt.reg_write(UC_ARM_REG_R0, da);
        });
    }
    if (std::strcmp(name, "strncat") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t da = rt.reg_read(UC_ARM_REG_R0);
            char* d = static_cast<char*>(rt.guest_to_host(da));
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (d && s) std::strncat(d, s, n);
            rt.reg_write(UC_ARM_REG_R0, da);
        });
    }
    if (std::strcmp(name, "strcmp") == 0) {
        return reg([](Arm32Runtime& rt) {
            const char* a = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* b = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            rt.reg_write(UC_ARM_REG_R0, (a && b) ? static_cast<uint32_t>(std::strcmp(a, b)) : 0);
        });
    }
    if (std::strcmp(name, "strncmp") == 0) {
        return reg([](Arm32Runtime& rt) {
            const char* a = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* b = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            rt.reg_write(UC_ARM_REG_R0, (a && b) ? static_cast<uint32_t>(std::strncmp(a, b, n)) : 0);
        });
    }
    if (std::strcmp(name, "strchr") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t sa = rt.reg_read(UC_ARM_REG_R0);
            const char* s = static_cast<const char*>(rt.guest_to_host(sa));
            int c = static_cast<int>(rt.reg_read(UC_ARM_REG_R1));
            const char* r = s ? std::strchr(s, c) : nullptr;
            rt.reg_write(UC_ARM_REG_R0, r ? (sa + static_cast<uint32_t>(r - s)) : 0);
        });
    }
    if (std::strcmp(name, "strstr") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t ha = rt.reg_read(UC_ARM_REG_R0);
            const char* h = static_cast<const char*>(rt.guest_to_host(ha));
            const char* n = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            const char* r = (h && n) ? std::strstr(h, n) : nullptr;
            rt.reg_write(UC_ARM_REG_R0, r ? (ha + static_cast<uint32_t>(r - h)) : 0);
        });
    }
    if (std::strcmp(name, "atoi") == 0) {
        return reg([](Arm32Runtime& rt) {
            const char* s = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            rt.reg_write(UC_ARM_REG_R0, s ? static_cast<uint32_t>(std::atoi(s)) : 0);
        });
    }

    // Formatting
    if (std::strcmp(name, "printf") == 0 || std::strcmp(name, "vprintf") == 0 || std::strcmp(name, "putchar") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, 0); });
    }
    if (std::strcmp(name, "vsprintf") == 0) {
        return reg([](Arm32Runtime& rt) {
            char* dst = static_cast<char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* fmt = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            const auto* va = static_cast<const uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R2)));
            int n = guest_vsnprintf(rt, dst, 4096, fmt, [&](int i) { return va ? va[i] : 0; });
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(n));
        });
    }
    if (std::strcmp(name, "sprintf") == 0) {
        return reg([](Arm32Runtime& rt) {
            char* dst = static_cast<char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* fmt = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            int n = guest_vsnprintf(rt, dst, 4096, fmt, [&](int i) {
                if (i == 0) return rt.reg_read(UC_ARM_REG_R2);
                if (i == 1) return rt.reg_read(UC_ARM_REG_R3);
                return rt.stack_arg(i - 2);
            });
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(n));
        });
    }

    // Math
    if (std::strcmp(name, "sqrt") == 0) {
        return reg([](Arm32Runtime& rt) {
            double v = pair_to_double(rt.reg_read(UC_ARM_REG_R0), rt.reg_read(UC_ARM_REG_R1));
            uint32_t lo, hi;
            double_to_pair(std::sqrt(v), lo, hi);
            rt.reg_write(UC_ARM_REG_R0, lo);
            rt.reg_write(UC_ARM_REG_R1, hi);
        });
    }

    // Files
    auto get_file = [](Arm32Runtime& rt, uint32_t handle) -> FILE* {
        if (handle < kFileHandleBase) return nullptr;
        uint32_t idx = (handle - kFileHandleBase) / 4u;
        return (idx < rt.files_.size()) ? rt.files_[idx] : nullptr;
    };
    if (std::strcmp(name, "fopen") == 0) {
        return reg([remap_path](Arm32Runtime& rt) {
            const char* p = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* m = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            std::string mapped = remap_path(p);
            FILE* f = std::fopen(mapped.c_str(), m ? m : "rb");
            if (!f) { rt.reg_write(UC_ARM_REG_R0, 0); return; }
            uint32_t idx = static_cast<uint32_t>(rt.files_.size());
            rt.files_.push_back(f);
            rt.reg_write(UC_ARM_REG_R0, kFileHandleBase + idx * 4u);
        });
    }
    if (std::strcmp(name, "fclose") == 0) {
        return reg([get_file](Arm32Runtime& rt) {
            uint32_t h = rt.reg_read(UC_ARM_REG_R0);
            if (FILE* f = get_file(rt, h)) {
                std::fclose(f);
                rt.files_[(h - kFileHandleBase) / 4u] = nullptr;
                rt.reg_write(UC_ARM_REG_R0, 0);
            } else {
                rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(-1));
            }
        });
    }
    if (std::strcmp(name, "fread") == 0) {
        return reg([get_file](Arm32Runtime& rt) {
            void* buf = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            uint32_t sz = rt.reg_read(UC_ARM_REG_R1);
            uint32_t cnt = rt.reg_read(UC_ARM_REG_R2);
            FILE* f = get_file(rt, rt.reg_read(UC_ARM_REG_R3));
            rt.reg_write(UC_ARM_REG_R0, (buf && f) ? static_cast<uint32_t>(std::fread(buf, sz, cnt, f)) : 0);
        });
    }
    if (std::strcmp(name, "fwrite") == 0) {
        return reg([get_file](Arm32Runtime& rt) {
            const void* buf = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            uint32_t sz = rt.reg_read(UC_ARM_REG_R1);
            uint32_t cnt = rt.reg_read(UC_ARM_REG_R2);
            FILE* f = get_file(rt, rt.reg_read(UC_ARM_REG_R3));
            rt.reg_write(UC_ARM_REG_R0, (buf && f) ? static_cast<uint32_t>(std::fwrite(buf, sz, cnt, f)) : 0);
        });
    }
    if (std::strcmp(name, "access") == 0) {
        return reg([remap_path](Arm32Runtime& rt) {
            const char* p = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            int mode = static_cast<int>(rt.reg_read(UC_ARM_REG_R1));
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(access(remap_path(p).c_str(), mode)));
        });
    }
    if (std::strcmp(name, "unlink") == 0) {
        return reg([remap_path](Arm32Runtime& rt) {
            const char* p = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(unlink(remap_path(p).c_str())));
        });
    }
    if (std::strcmp(name, "rename") == 0) {
        return reg([remap_path](Arm32Runtime& rt) {
            const char* a = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            const char* b = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(std::rename(remap_path(a).c_str(), remap_path(b).c_str())));
        });
    }
    if (std::strcmp(name, "stat") == 0) {
        return reg([remap_path](Arm32Runtime& rt) {
            const char* p = static_cast<const char*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            auto* out = static_cast<BionicArmStat*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1)));
            struct stat st{};
            int rc = stat(remap_path(p).c_str(), &st);
            if (rc == 0 && out) {
                std::memset(out, 0, sizeof(*out));
                out->st_dev = st.st_dev;
                out->__st_ino = static_cast<uint32_t>(st.st_ino);
                out->st_mode = st.st_mode;
                out->st_nlink = st.st_nlink;
                out->st_size = st.st_size;
                out->st_blksize = static_cast<uint32_t>(st.st_blksize);
                out->st_blocks = static_cast<uint64_t>(st.st_blocks);
                out->bionic_mtime = static_cast<uint32_t>(st.st_mtim.tv_sec);
                out->st_ino = st.st_ino;
            }
            rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(rc));
        });
    }

    // Time
    if (std::strcmp(name, "time") == 0) {
        return reg([](Arm32Runtime& rt) {
            uint32_t t = static_cast<uint32_t>(std::time(nullptr));
            if (auto* p = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)))) *p = t;
            rt.reg_write(UC_ARM_REG_R0, t);
        });
    }
    if (std::strcmp(name, "gettimeofday") == 0) {
        return reg([](Arm32Runtime& rt) {
            struct timeval tv{};
            gettimeofday(&tv, nullptr);
            if (auto* out = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)))) {
                out[0] = static_cast<uint32_t>(tv.tv_sec);
                out[1] = static_cast<uint32_t>(tv.tv_usec);
            }
            rt.reg_write(UC_ARM_REG_R0, 0);
        });
    }
    if (std::strcmp(name, "localtime") == 0 || std::strcmp(name, "gmtime") == 0) {
        bool is_gm = (std::strcmp(name, "gmtime") == 0);
        return reg([is_gm](Arm32Runtime& rt) {
            uint32_t tm_addr = kJniBase + 0x0400u;
            time_t t = std::time(nullptr);
            if (auto* tp = static_cast<uint32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)))) t = static_cast<time_t>(*tp);
            std::tm* res = is_gm ? std::gmtime(&t) : std::localtime(&t);
            if (res) {
                auto* dst = static_cast<int32_t*>(rt.guest_to_host(tm_addr));
                dst[0] = res->tm_sec; dst[1] = res->tm_min; dst[2] = res->tm_hour;
                dst[3] = res->tm_mday; dst[4] = res->tm_mon; dst[5] = res->tm_year;
                dst[6] = res->tm_wday; dst[7] = res->tm_yday; dst[8] = res->tm_isdst;
            }
            rt.reg_write(UC_ARM_REG_R0, tm_addr);
        });
    }

    // Extra AEABI / libc / pthread shims for Zenonia 3 & 4 ARM32
    if (std::strcmp(name, "__aeabi_memclr") == 0 || std::strcmp(name, "__aeabi_memclr4") == 0 ||
        std::strcmp(name, "__aeabi_memclr8") == 0) {
        return reg([](Arm32Runtime& rt) {
            void* dst = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            uint32_t n = rt.reg_read(UC_ARM_REG_R1);
            if (dst && n) std::memset(dst, 0, n);
        });
    }
    if (std::strcmp(name, "__aeabi_memcpy") == 0 || std::strcmp(name, "__aeabi_memcpy4") == 0 ||
        std::strcmp(name, "__aeabi_memcpy8") == 0) {
        return reg([](Arm32Runtime& rt) {
            void* dst = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            const void* src = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (dst && src && n) std::memcpy(dst, src, n);
        });
    }
    if (std::strcmp(name, "__aeabi_memmove") == 0 || std::strcmp(name, "__aeabi_memmove4") == 0) {
        return reg([](Arm32Runtime& rt) {
            void* dst = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            const void* src = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1));
            uint32_t n = rt.reg_read(UC_ARM_REG_R2);
            if (dst && src && n) std::memmove(dst, src, n);
        });
    }
    if (std::strcmp(name, "__aeabi_memset") == 0 || std::strcmp(name, "__aeabi_memset4") == 0) {
        return reg([](Arm32Runtime& rt) {
            void* dst = rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0));
            uint32_t n = rt.reg_read(UC_ARM_REG_R1);
            int c = static_cast<int>(rt.reg_read(UC_ARM_REG_R2) & 0xFFu);
            if (dst && n) std::memset(dst, c, n);
        });
    }
    if (std::strcmp(name, "__cxa_guard_acquire") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto* g = static_cast<uint8_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            rt.reg_write(UC_ARM_REG_R0, (g && *g == 0) ? 1u : 0u);
        });
    }
    if (std::strcmp(name, "__cxa_guard_release") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto* g = static_cast<uint8_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            if (g) *g = 1;
        });
    }
    if (std::strcmp(name, "pthread_mutex_lock") == 0 || std::strcmp(name, "pthread_mutex_unlock") == 0 ||
        std::strcmp(name, "pthread_key_create") == 0 || std::strcmp(name, "pthread_key_delete") == 0 ||
        std::strcmp(name, "pthread_setspecific") == 0 || std::strcmp(name, "pthread_getspecific") == 0 ||
        std::strcmp(name, "pthread_create") == 0 || std::strcmp(name, "__gnu_Unwind_Find_exidx") == 0 ||
        std::strcmp(name, "__google_potentially_blocking_region_begin") == 0 ||
        std::strcmp(name, "__google_potentially_blocking_region_end") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, 0); });
    }
    if (std::strcmp(name, "ceilf") == 0) {
        return reg([](Arm32Runtime& rt) {
            float v = std::ceil(bits_to_float(rt.reg_read(UC_ARM_REG_R0)));
            uint32_t bits = 0;
            std::memcpy(&bits, &v, 4);
            rt.reg_write(UC_ARM_REG_R0, bits);
        });
    }
    if (std::strcmp(name, "fflush") == 0 || std::strcmp(name, "fputc") == 0 ||
        std::strcmp(name, "fputs") == 0 || std::strcmp(name, "putchar") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, 0); });
    }

    // Offline-safe sockets
    if (std::strcmp(name, "socket") == 0 || std::strcmp(name, "connect") == 0 ||
        std::strcmp(name, "send") == 0 || std::strcmp(name, "recv") == 0 ||
        std::strcmp(name, "sendto") == 0 || std::strcmp(name, "recvfrom") == 0 ||
        std::strcmp(name, "select") == 0 || std::strcmp(name, "fcntl") == 0 ||
        std::strcmp(name, "close") == 0 ||
        std::strcmp(name, "shutdown") == 0 || std::strcmp(name, "inet_addr") == 0) {
        return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, static_cast<uint32_t>(-1)); });
    }

    // OpenGL ES 1.1 -> gles1_bridge (zero-copy pointer translation, works on Desktop GL & Android GLES2!)
    if (std::strcmp(name, "glActiveTexture") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glActiveTexture"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glBindTexture") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLuint)>(gles1_resolve_symbol("glBindTexture"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), rt.reg_read(UC_ARM_REG_R1));
        });
    }
    if (std::strcmp(name, "glClear") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLbitfield)>(gles1_resolve_symbol("glClear"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glClearColorx") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLfloat, GLfloat, GLfloat, GLfloat)>(gles1_resolve_symbol("glClearColor"));
            if (fn) fn(fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R0))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R1))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R2))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R3))));
        });
    }
    if (std::strcmp(name, "glDisable") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glDisable"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glDisableClientState") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glDisableClientState"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glEnable") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glEnable"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glEnableClientState") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glEnableClientState"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glGenTextures") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLsizei, GLuint*)>(gles1_resolve_symbol("glGenTextures"));
            if (fn) fn(static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R0)),
                       static_cast<GLuint*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R1))));
        });
    }
    if (std::strcmp(name, "glHint") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLenum)>(gles1_resolve_symbol("glHint"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), rt.reg_read(UC_ARM_REG_R1));
        });
    }
    if (std::strcmp(name, "glLoadIdentity") == 0) {
        return reg([](Arm32Runtime&) {
            auto fn = reinterpret_cast<void (*)()>(gles1_resolve_symbol("glLoadIdentity"));
            if (fn) fn();
        });
    }
    if (std::strcmp(name, "glMatrixMode") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum)>(gles1_resolve_symbol("glMatrixMode"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0));
        });
    }
    if (std::strcmp(name, "glOrthof") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)>(gles1_resolve_symbol("glOrthof"));
            if (fn) fn(bits_to_float(rt.reg_read(UC_ARM_REG_R0)), bits_to_float(rt.reg_read(UC_ARM_REG_R1)),
                       bits_to_float(rt.reg_read(UC_ARM_REG_R2)), bits_to_float(rt.reg_read(UC_ARM_REG_R3)),
                       bits_to_float(rt.stack_arg(0)), bits_to_float(rt.stack_arg(1)));
        });
    }
    if (std::strcmp(name, "glFrustumx") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)>(gles1_resolve_symbol("glFrustumf"));
            if (fn) fn(fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R0))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R1))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R2))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R3))),
                       fixed_to_float(static_cast<int32_t>(rt.stack_arg(0))),
                       fixed_to_float(static_cast<int32_t>(rt.stack_arg(1))));
        });
    }
    if (std::strcmp(name, "glTranslatex") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLfloat, GLfloat, GLfloat)>(gles1_resolve_symbol("glTranslatef"));
            if (fn) fn(fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R0))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R1))),
                       fixed_to_float(static_cast<int32_t>(rt.reg_read(UC_ARM_REG_R2))));
        });
    }
    if (std::strcmp(name, "glMultMatrixx") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(const GLfloat*)>(gles1_resolve_symbol("glMultMatrixf"));
            const auto* m = static_cast<const int32_t*>(rt.guest_to_host(rt.reg_read(UC_ARM_REG_R0)));
            if (fn && m) {
                GLfloat mf[16];
                for (int i = 0; i < 16; ++i) mf[i] = fixed_to_float(m[i]);
                fn(mf);
            }
        });
    }
    if (std::strcmp(name, "glTexEnvf") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLenum, GLfloat)>(gles1_resolve_symbol("glTexEnvf"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), rt.reg_read(UC_ARM_REG_R1), bits_to_float(rt.reg_read(UC_ARM_REG_R2)));
        });
    }
    if (std::strcmp(name, "glTexParameterx") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLenum, GLint)>(gles1_resolve_symbol("glTexParameterx"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), rt.reg_read(UC_ARM_REG_R1),
                       static_cast<GLint>(rt.reg_read(UC_ARM_REG_R2)));
        });
    }
    if (std::strcmp(name, "glTexImage2D") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)>(
                gles1_resolve_symbol("glTexImage2D"));
            if (fn) {
                fn(rt.reg_read(UC_ARM_REG_R0), static_cast<GLint>(rt.reg_read(UC_ARM_REG_R1)),
                   static_cast<GLint>(rt.reg_read(UC_ARM_REG_R2)), static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R3)),
                   static_cast<GLsizei>(rt.stack_arg(0)), static_cast<GLint>(rt.stack_arg(1)),
                   rt.stack_arg(2), rt.stack_arg(3), rt.guest_to_host(rt.stack_arg(4)));
            }
        });
    }
    if (std::strcmp(name, "glTexSubImage2D") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*)>(
                gles1_resolve_symbol("glTexSubImage2D"));
            if (fn) {
                fn(rt.reg_read(UC_ARM_REG_R0), static_cast<GLint>(rt.reg_read(UC_ARM_REG_R1)),
                   static_cast<GLint>(rt.reg_read(UC_ARM_REG_R2)), static_cast<GLint>(rt.reg_read(UC_ARM_REG_R3)),
                   static_cast<GLsizei>(rt.stack_arg(0)), static_cast<GLsizei>(rt.stack_arg(1)),
                   rt.stack_arg(2), rt.stack_arg(3), rt.guest_to_host(rt.stack_arg(4)));
            }
        });
    }
    if (std::strcmp(name, "glVertexPointer") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLint, GLenum, GLsizei, const void*)>(gles1_resolve_symbol("glVertexPointer"));
            if (fn) fn(static_cast<GLint>(rt.reg_read(UC_ARM_REG_R0)), rt.reg_read(UC_ARM_REG_R1),
                       static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R2)), rt.guest_to_host(rt.reg_read(UC_ARM_REG_R3)));
        });
    }
    if (std::strcmp(name, "glTexCoordPointer") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLint, GLenum, GLsizei, const void*)>(gles1_resolve_symbol("glTexCoordPointer"));
            if (fn) fn(static_cast<GLint>(rt.reg_read(UC_ARM_REG_R0)), rt.reg_read(UC_ARM_REG_R1),
                       static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R2)), rt.guest_to_host(rt.reg_read(UC_ARM_REG_R3)));
        });
    }
    if (std::strcmp(name, "glColorPointer") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLint, GLenum, GLsizei, const void*)>(gles1_resolve_symbol("glColorPointer"));
            if (fn) fn(static_cast<GLint>(rt.reg_read(UC_ARM_REG_R0)), rt.reg_read(UC_ARM_REG_R1),
                       static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R2)), rt.guest_to_host(rt.reg_read(UC_ARM_REG_R3)));
        });
    }
    if (std::strcmp(name, "glNormalPointer") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLsizei, const void*)>(gles1_resolve_symbol("glNormalPointer"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R1)),
                       rt.guest_to_host(rt.reg_read(UC_ARM_REG_R2)));
        });
    }
    if (std::strcmp(name, "glDrawArrays") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLenum, GLint, GLsizei)>(gles1_resolve_symbol("glDrawArrays"));
            if (fn) fn(rt.reg_read(UC_ARM_REG_R0), static_cast<GLint>(rt.reg_read(UC_ARM_REG_R1)),
                       static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R2)));
        });
    }
    if (std::strcmp(name, "glViewport") == 0) {
        return reg([](Arm32Runtime& rt) {
            auto fn = reinterpret_cast<void (*)(GLint, GLint, GLsizei, GLsizei)>(gles1_resolve_symbol("glViewport"));
            if (fn) fn(static_cast<GLint>(rt.reg_read(UC_ARM_REG_R0)), static_cast<GLint>(rt.reg_read(UC_ARM_REG_R1)),
                       static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R2)), static_cast<GLsizei>(rt.reg_read(UC_ARM_REG_R3)));
        });
    }

    std::fprintf(stderr, "[Arm32Runtime] UNRESOLVED IMPORT (stubbing): %s\n", name);
    return reg([](Arm32Runtime& rt) { rt.reg_write(UC_ARM_REG_R0, 0); });
}

bool Arm32Runtime::load_elf(const uint8_t* data, size_t size) {
    if (!uc_ || size < sizeof(Elf32_Ehdr)) return false;
    const auto* ehdr = reinterpret_cast<const Elf32_Ehdr*>(data);
    if (std::memcmp(ehdr->e_ident, ELFMAG, SELFMAG) != 0 ||
        ehdr->e_ident[EI_CLASS] != ELFCLASS32 ||
        ehdr->e_machine != EM_ARM ||
        ehdr->e_type != ET_DYN) {
        std::fprintf(stderr, "[Arm32Runtime] Unsupported ELF (expected 32-bit ARM ET_DYN)\n");
        return false;
    }

    const auto* phdrs = reinterpret_cast<const Elf32_Phdr*>(data + ehdr->e_phoff);
    uint32_t min_vaddr = UINT32_MAX, max_vaddr = 0;
    const Elf32_Phdr* dyn_phdr = nullptr;
    for (uint16_t i = 0; i < ehdr->e_phnum; ++i) {
        if (phdrs[i].p_type == PT_LOAD) {
            min_vaddr = std::min<uint32_t>(min_vaddr, phdrs[i].p_vaddr);
            max_vaddr = std::max<uint32_t>(max_vaddr, phdrs[i].p_vaddr + phdrs[i].p_memsz);
        } else if (phdrs[i].p_type == PT_DYNAMIC) {
            dyn_phdr = &phdrs[i];
        }
    }
    if (min_vaddr >= max_vaddr || !dyn_phdr || (max_vaddr - min_vaddr) > kElfSize) {
        std::fprintf(stderr, "[Arm32Runtime] Invalid PT_LOAD or exceeds 16MB ELF arena\n");
        return false;
    }

    elf_load_bias_ = kElfBase - (min_vaddr & ~4095u);

    for (uint16_t i = 0; i < ehdr->e_phnum; ++i) {
        if (phdrs[i].p_type != PT_LOAD) continue;
        void* dst = guest_to_host(elf_load_bias_ + phdrs[i].p_vaddr);
        if (phdrs[i].p_filesz > 0) std::memcpy(dst, data + phdrs[i].p_offset, phdrs[i].p_filesz);
        if (phdrs[i].p_memsz > phdrs[i].p_filesz) {
            std::memset(static_cast<uint8_t*>(dst) + phdrs[i].p_filesz, 0, phdrs[i].p_memsz - phdrs[i].p_filesz);
        }
    }

    const Elf32_Sym* symtab = nullptr;
    const char* strtab = nullptr;
    const Elf32_Rel* rel = nullptr;
    size_t rel_sz = 0;
    const Elf32_Rel* jmprel = nullptr;
    size_t jmprel_sz = 0;
    const uint32_t* sysv_hash = nullptr;
    const uint32_t* gnu_hash = nullptr;
    uint32_t init_fn = 0;
    const uint32_t* init_array = nullptr;
    size_t init_array_sz = 0;

    const auto* dyn = static_cast<const Elf32_Dyn*>(guest_to_host(elf_load_bias_ + dyn_phdr->p_vaddr));
    for (; dyn->d_tag != DT_NULL; ++dyn) {
        switch (dyn->d_tag) {
            case DT_SYMTAB: symtab = static_cast<const Elf32_Sym*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_STRTAB: strtab = static_cast<const char*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_REL: rel = static_cast<const Elf32_Rel*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_RELSZ: rel_sz = dyn->d_un.d_val; break;
            case DT_JMPREL: jmprel = static_cast<const Elf32_Rel*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_PLTRELSZ: jmprel_sz = dyn->d_un.d_val; break;
            case DT_HASH: sysv_hash = static_cast<const uint32_t*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_GNU_HASH: gnu_hash = static_cast<const uint32_t*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_INIT: init_fn = elf_load_bias_ + dyn->d_un.d_ptr; break;
            case DT_INIT_ARRAY: init_array = static_cast<const uint32_t*>(guest_to_host(elf_load_bias_ + dyn->d_un.d_ptr)); break;
            case DT_INIT_ARRAYSZ: init_array_sz = dyn->d_un.d_val; break;
            default: break;
        }
    }

    size_t sym_count = 0;
    if (sysv_hash) {
        sym_count = sysv_hash[1];
    } else if (gnu_hash) {
        uint32_t nbuckets = gnu_hash[0], symoffset = gnu_hash[1], bloom_size = gnu_hash[2];
        const uint32_t* buckets = gnu_hash + 4 + bloom_size;
        const uint32_t* chain = buckets + nbuckets;
        uint32_t max_sym = symoffset;
        for (uint32_t i = 0; i < nbuckets; ++i) max_sym = std::max(max_sym, buckets[i]);
        if (max_sym >= symoffset) {
            while ((chain[max_sym - symoffset] & 1u) == 0) ++max_sym;
            sym_count = max_sym + 1;
        }
    }

    for (size_t i = 1; i < sym_count; ++i) {
        if (symtab[i].st_shndx != SHN_UNDEF && symtab[i].st_name != 0) {
            exports_[strtab + symtab[i].st_name] = elf_load_bias_ + symtab[i].st_value;
        }
    }

    auto resolve_sym = [&](uint32_t idx) -> uint32_t {
        if (idx == 0) return 0;
        const Elf32_Sym& s = symtab[idx];
        const char* name = strtab + s.st_name;
        if (s.st_shndx != SHN_UNDEF) return elf_load_bias_ + s.st_value;
        return resolve_import(name);
    };

    auto apply_rels = [&](const Elf32_Rel* table, size_t byte_sz) {
        if (!table || byte_sz == 0) return;
        size_t cnt = byte_sz / sizeof(Elf32_Rel);
        for (size_t i = 0; i < cnt; ++i) {
            uint32_t type = ELF32_R_TYPE(table[i].r_info);
            uint32_t sym = ELF32_R_SYM(table[i].r_info);
            auto* loc = static_cast<uint32_t*>(guest_to_host(elf_load_bias_ + table[i].r_offset));
            if (!loc) continue;
            switch (type) {
                case R_ARM_NONE: break;
                case R_ARM_RELATIVE: *loc += elf_load_bias_; break;
                case R_ARM_GLOB_DAT:
                case R_ARM_JUMP_SLOT: *loc = resolve_sym(sym); break;
                case R_ARM_ABS32: *loc += resolve_sym(sym); break;
                default:
                    std::fprintf(stderr, "[Arm32Runtime] Unhandled ARM reloc %u\n", type);
                    break;
            }
        }
    };

    apply_rels(rel, rel_sz);
    apply_rels(jmprel, jmprel_sz);

    // Run constructors
    if (init_fn) call(init_fn);
    if (init_array && init_array_sz) {
        size_t n = init_array_sz / 4;
        for (size_t i = 0; i < n; ++i) {
            uint32_t fn = init_array[i];
            if (fn && fn != 0xFFFFFFFFu) call(fn);
        }
    }

    std::fprintf(stderr, "[Arm32Runtime] Loaded ARM32 ELF at 0x%08x (%zu exports, %zu trampolines)\n",
                 elf_load_bias_, exports_.size(), trampolines_.size());
    return true;
}

uint32_t Arm32Runtime::find_symbol(const char* name) const {
    auto it = exports_.find(name);
    return (it != exports_.end()) ? it->second : 0;
}

} // namespace zen
