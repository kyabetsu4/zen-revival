#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace zen {

using SymbolResolver = void* (*)(const char* name, void* user_data);

// Custom 32-bit x86 Android ELF (.so) loader with symbol shimming and runtime hooking.
class ElfLoader {
public:
    ElfLoader() = default;
    ~ElfLoader();

    ElfLoader(const ElfLoader&) = delete;
    ElfLoader& operator=(const ElfLoader&) = delete;

    // Load a 32-bit x86 ET_DYN ELF from memory, resolve external imports via `resolver`,
    // apply relocations, and execute DT_INIT / DT_INIT_ARRAY constructors.
    bool load_from_memory(const uint8_t* data, size_t size, SymbolResolver resolver, void* user_data);

    // Look up an exported symbol by exact name (mangled C++ or C/JNI name).
    void* find_symbol(const char* name) const;

    // Patch a loaded function to immediately return (0xC3 = x86 `ret`) — ideal for
    // disabling on-screen touch controller draw functions cleanly at runtime.
    bool patch_return_void(const char* symbol_name);

    // Patch a loaded function to return an integer constant (`mov eax, val; ret`).
    bool patch_return_int(const char* symbol_name, int32_t value);

    // Run DT_FINI_ARRAY / DT_FINI and unmap memory.
    void unload();

    uintptr_t load_bias() const { return load_bias_; }

private:
    void* mapped_base_ = nullptr;
    size_t mapped_size_ = 0;
    uintptr_t load_bias_ = 0;

    std::unordered_map<std::string, void*> exports_;
    std::vector<void (*)()> fini_funcs_;
};

} // namespace zen
