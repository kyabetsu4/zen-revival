#include "zen/bionic_shim.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <link.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

extern "C" {
int __cxa_atexit(void (*func)(void*), void* arg, void* dso_handle);
void __cxa_finalize(void* dso_handle);
int __cxa_guard_acquire(int64_t* guard);
void __cxa_guard_release(int64_t* guard);
void __cxa_pure_virtual();
}

namespace zen {

namespace {

std::string g_save_dir;
uintptr_t g_stack_chk_guard = 0x5A3E7B19u;

// Remap Android internal storage paths if a game constructs /data/data/... paths directly
std::string remap_path(const char* path) {
    if (!path) return {};
    std::string p(path);
    if (!g_save_dir.empty() && p.rfind("/data/data/", 0) == 0) {
        auto last_slash = p.find_last_of('/');
        std::string fname = (last_slash != std::string::npos) ? p.substr(last_slash + 1) : p;
        return g_save_dir + "/" + fname;
    }
    return p;
}

// Android 32-bit x86 Bionic `struct stat` (96 bytes, identical to Linux x86 stat64)
struct BionicStat32 {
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
    uint32_t st_atime_sec;
    uint32_t st_atime_nsec;
    uint32_t st_mtime_sec;
    uint32_t st_mtime_nsec;
    uint32_t st_ctime_sec;
    uint32_t st_ctime_nsec;
    uint64_t st_ino;
} __attribute__((packed));

int* shim_errno() {
    return __errno_location();
}

int shim_android_log_print(int prio, const char* tag, const char* fmt, ...) {
    static const bool verbose = (std::getenv("ZEN_VERBOSE_LOG") != nullptr);
    if (!verbose && prio <= 4) {
        return 0;
    }
    va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "[AndroidLog/%d:%s] ", prio, tag ? tag : "?");
    int r = std::vfprintf(stderr, fmt ? fmt : "", ap);
    std::fprintf(stderr, "\n");
    va_end(ap);
    return r;
}

void shim_stack_chk_fail() {
    std::fprintf(stderr, "[BionicShim] FATAL: __stack_chk_fail triggered!\n");
    std::abort();
}

FILE* shim_fopen(const char* path, const char* mode) {
    std::string mapped = remap_path(path);
    FILE* f = std::fopen(mapped.c_str(), mode);
    if (!f) {
        std::fprintf(stderr, "[BionicShim] fopen('%s', '%s') -> NULL\n", mapped.c_str(), mode ? mode : "");
    }
    return f;
}

int shim_access(const char* path, int mode) {
    std::string mapped = remap_path(path);
    return access(mapped.c_str(), mode);
}

int shim_unlink(const char* path) {
    std::string mapped = remap_path(path);
    return unlink(mapped.c_str());
}

int shim_rename(const char* oldp, const char* newp) {
    std::string m1 = remap_path(oldp);
    std::string m2 = remap_path(newp);
    return std::rename(m1.c_str(), m2.c_str());
}

int shim_stat(const char* path, BionicStat32* out) {
    std::string mapped = remap_path(path);
    struct stat st{};
    int rc = stat(mapped.c_str(), &st);
    if (rc == 0 && out) {
        std::memset(out, 0, sizeof(*out));
        out->st_dev = st.st_dev;
        out->__st_ino = static_cast<uint32_t>(st.st_ino);
        out->st_mode = st.st_mode;
        out->st_nlink = st.st_nlink;
        out->st_uid = st.st_uid;
        out->st_gid = st.st_gid;
        out->st_rdev = st.st_rdev;
        out->st_size = st.st_size;
        out->st_blksize = static_cast<uint32_t>(st.st_blksize);
        out->st_blocks = static_cast<uint64_t>(st.st_blocks);
        out->st_atime_sec = static_cast<uint32_t>(st.st_atim.tv_sec);
        out->st_atime_nsec = static_cast<uint32_t>(st.st_atim.tv_nsec);
        out->st_mtime_sec = static_cast<uint32_t>(st.st_mtim.tv_sec);
        out->st_mtime_nsec = static_cast<uint32_t>(st.st_mtim.tv_nsec);
        out->st_ctime_sec = static_cast<uint32_t>(st.st_ctim.tv_sec);
        out->st_ctime_nsec = static_cast<uint32_t>(st.st_ctim.tv_nsec);
        out->st_ino = st.st_ino;
    }
    return rc;
}

// Offline-safe socket stub (prevents legacy Gamevil servers from hanging the game)
int shim_connect(int, const struct sockaddr*, socklen_t) {
    errno = ENETUNREACH;
    return -1;
}

int shim_blocking_region_begin() { return 0; }
void shim_blocking_region_end(int) {}

// Bionic 32-bit __sF (stdin/stdout/stderr array of 3x struct __sFILE)
alignas(8) unsigned char g_bionic_sF[3 * 88] = {};

} // namespace

void bionic_set_save_dir(const std::string& save_dir) {
    g_save_dir = save_dir;
}

void* bionic_resolve_symbol(const char* name) {
    if (!name) return nullptr;

#define SYM(n, fn) if (std::strcmp(name, n) == 0) return reinterpret_cast<void*>(fn)

    // Android / Bionic runtime
    SYM("__android_log_print", shim_android_log_print);
    SYM("__errno", shim_errno);
    SYM("__stack_chk_fail", shim_stack_chk_fail);
    if (std::strcmp(name, "__stack_chk_guard") == 0) return &g_stack_chk_guard;

    // C++ ABI runtime
    SYM("__cxa_atexit", __cxa_atexit);
    SYM("__cxa_finalize", __cxa_finalize);
    SYM("__cxa_guard_acquire", __cxa_guard_acquire);
    SYM("__cxa_guard_release", __cxa_guard_release);
    SYM("__cxa_pure_virtual", __cxa_pure_virtual);

    // File / path shims
    SYM("fopen", shim_fopen);
    SYM("access", shim_access);
    SYM("unlink", shim_unlink);
    SYM("rename", shim_rename);
    SYM("stat", shim_stat);
    SYM("fclose", std::fclose);
    SYM("feof", std::feof);
    SYM("fread", std::fread);
    SYM("fwrite", std::fwrite);

    // Memory & strings
    SYM("malloc", std::malloc);
    SYM("calloc", std::calloc);
    SYM("realloc", std::realloc);
    SYM("free", std::free);
    SYM("memcpy", std::memcpy);
    SYM("memmove", std::memmove);
    SYM("memset", std::memset);
    SYM("memcmp", std::memcmp);
    SYM("strcat", std::strcat);
    SYM("strncat", std::strncat);
    SYM("strchr", static_cast<char* (*)(char*, int)>(std::strchr));
    SYM("strrchr", static_cast<char* (*)(char*, int)>(std::strrchr));
    SYM("strcmp", std::strcmp);
    SYM("strncmp", std::strncmp);
    SYM("strcpy", std::strcpy);
    SYM("strncpy", std::strncpy);
    SYM("strlen", std::strlen);
    SYM("strstr", static_cast<char* (*)(char*, const char*)>(std::strstr));
    SYM("atoi", std::atoi);
    SYM("atol", std::atol);
    SYM("atof", std::atof);

    // Formatting & process
    SYM("printf", std::printf);
    SYM("vprintf", std::vprintf);
    SYM("sprintf", std::sprintf);
    SYM("vsprintf", std::vsprintf);
    SYM("snprintf", std::snprintf);
    SYM("vsnprintf", std::vsnprintf);
    SYM("exit", std::exit);

    // Time
    SYM("time", std::time);
    SYM("gmtime", std::gmtime);
    SYM("localtime", std::localtime);

    // Sockets
    SYM("socket", socket);
    SYM("connect", shim_connect);
    SYM("sendto", sendto);
    SYM("recvfrom", recvfrom);
    SYM("shutdown", shutdown);
    SYM("inet_addr", inet_addr);

    // Bionic NDK runtime helpers (used by Zenonia 4)
    SYM("__google_potentially_blocking_region_begin", shim_blocking_region_begin);
    SYM("__google_potentially_blocking_region_end", shim_blocking_region_end);
    SYM("__sF", g_bionic_sF);

    // Additional POSIX / libc symbols (used by Zenonia 4)
    SYM("fseek", std::fseek);
    SYM("ftell", std::ftell);
    SYM("fputc", std::fputc);
    SYM("fputs", std::fputs);
    SYM("putchar", std::putchar);
    SYM("gettimeofday", gettimeofday);
    SYM("fcntl", fcntl);
    SYM("select", select);
    SYM("close", close);
    SYM("write", write);
    SYM("send", send);
    SYM("recv", recv);
    SYM("ceilf", static_cast<float (*)(float)>(std::ceil));
    SYM("strtok", std::strtok);
    SYM("memchr", static_cast<void* (*)(void*, int, size_t)>(std::memchr));
    SYM("strerror", std::strerror);
    SYM("abort", std::abort);
    SYM("syscall", syscall);
    SYM("dl_iterate_phdr", dl_iterate_phdr);

#undef SYM
    return nullptr;
}

} // namespace zen
