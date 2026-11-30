#pragma once

#include <string>

namespace zen {

// Provides Android Bionic (32-bit x86) -> Linux glibc ABI shim resolution.
// Also supports redirecting Android app data paths (e.g. /data/data/...) to `save_dir`.
void bionic_set_save_dir(const std::string& save_dir);
void* bionic_resolve_symbol(const char* name);

} // namespace zen
