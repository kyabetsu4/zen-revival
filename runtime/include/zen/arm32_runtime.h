#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

struct uc_struct;
using uc_engine = struct uc_struct;

namespace zen {

class ApkVfs;
class AudioMixer;

// Reusable in-process ARM32 (armeabi / armeabi-v7a) Android .so runtime powered by Unicorn JIT.
// Uses uc_mem_map_ptr so guest ELF, heap, stack, and JNI memory are directly accessible from the
// host at zero-copy speed (OpenGL textures/vertices, libc, Fake JNI).
class Arm32Runtime {
public:
    using TrampolineHandler = std::function<void(Arm32Runtime&)>;
    using JniCallback = std::function<uint32_t(Arm32Runtime&, const std::vector<uint32_t>& args)>;

    Arm32Runtime() = default;
    ~Arm32Runtime();

    Arm32Runtime(const Arm32Runtime&) = delete;
    Arm32Runtime& operator=(const Arm32Runtime&) = delete;

    // Initialize Unicorn ARM32 engine and map zero-copy memory arenas.
    bool init(const std::string& save_dir);

    // Load a 32-bit ARM ET_DYN ELF (.so) from memory, apply ARM relocations, and run constructors.
    bool load_elf(const uint8_t* data, size_t size);

    // Look up an exported ARM/Thumb symbol address (preserves bit 0 for Thumb).
    uint32_t find_symbol(const char* name) const;

    // Call an ARM/Thumb function with up to 6 integer/pointer arguments; returns R0.
    uint32_t call(uint32_t func_addr,
                  uint32_t a0 = 0, uint32_t a1 = 0,
                  uint32_t a2 = 0, uint32_t a3 = 0,
                  uint32_t a4 = 0, uint32_t a5 = 0);

    // Register a Java static/instance method handler for the ARM32 Fake JNI layer.
    void register_jni_method(const std::string& class_name,
                             const std::string& method_name,
                             const std::string& signature,
                             JniCallback cb);

    // Guest JNI helpers
    uint32_t jni_env_addr() const { return jni_env_ptr_addr_; }
    uint32_t java_vm_addr() const { return java_vm_ptr_addr_; }
    uint32_t jni_find_class(const std::string& name);
    uint32_t jni_new_string_utf(const std::string& s);
    std::string jni_get_string_utf(uint32_t jstr) const;
    uint32_t jni_new_byte_array(const uint8_t* data, size_t len);
    uint32_t jni_new_byte_array(const std::vector<uint8_t>& data);

    // Guest memory & register helpers (for handlers)
    void* guest_to_host(uint32_t addr) const;
    uint32_t guest_malloc(uint32_t size);
    void guest_free(uint32_t addr);
    uint32_t reg_read(int reg_id) const;
    void reg_write(int reg_id, uint32_t val);
    uint32_t stack_arg(int index) const; // index 0 = 5th arg (at [SP+0])

    void shutdown();

private:
    struct Region {
        uint32_t guest_base = 0;
        uint32_t size = 0;
        uint8_t* host_ptr = nullptr;
    };

    struct JniObject {
        enum class Kind { Class, String, ByteArray } kind = Kind::Class;
        std::string str_val;
        uint32_t data_addr = 0;
        uint32_t data_len = 0;
    };

    struct JniMethod {
        std::string class_name;
        std::string method_name;
        std::string signature;
        std::vector<char> param_types;
        JniCallback cb;
    };

    uint32_t alloc_trampoline(const std::string& name, TrampolineHandler handler);
    uint32_t resolve_import(const char* name);
    void setup_jni_tables();
    void handle_trampoline(uint32_t addr);
    static void uc_trampoline_hook(uc_engine* uc, uint64_t address, uint32_t size, void* user_data);

    uc_engine* uc_ = nullptr;
    std::string save_dir_;

    // Backing host memory regions
    Region elf_region_;
    Region heap_region_;
    Region stack_region_;
    Region jni_region_;
    Region tramp_region_;

    uint32_t elf_load_bias_ = 0;
    uint32_t heap_bump_ = 0;
    uint32_t stack_top_ = 0;
    uint32_t stack_chk_guard_addr_ = 0;
    uint32_t errno_addr_ = 0;

    std::unordered_map<std::string, uint32_t> exports_;
    std::vector<TrampolineHandler> trampolines_;
    std::unordered_map<std::string, uint32_t> import_cache_;

    // Guest FILE* handle table (1-based IDs stored as guest pointers 0x30080000 + id*4)
    std::vector<FILE*> files_;

    // Guest Fake JNI state
    uint32_t jni_env_ptr_addr_ = 0;
    uint32_t java_vm_ptr_addr_ = 0;
    std::vector<JniObject> jni_objects_;
    std::unordered_map<std::string, uint32_t> jni_classes_;
    std::unordered_map<std::string, JniCallback> jni_handlers_;
    std::vector<JniMethod> jni_methods_;
    std::unordered_map<std::string, uint32_t> jni_method_cache_;
};

} // namespace zen
