#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace zen {

// Lightweight APK/ZIP asset reader + isolated per-game save directory.
class ApkVfs {
public:
    ApkVfs() = default;
    ~ApkVfs() = default;

    bool open_apk(const std::string& apk_path);
    void set_save_dir(const std::string& save_dir);

    const std::string& apk_path() const { return apk_path_; }
    const std::string& save_dir() const { return save_dir_; }

    // Check if an entry exists in the APK (supports both "assets/foo" and "foo").
    bool asset_exists(const std::string& rel_path) const;

    // Return uncompressed byte size of an asset, or 0 if not found.
    uint32_t asset_size(const std::string& rel_path) const;

    // Read an asset from the APK into `out`. Returns false if not found or inflate fails.
    bool read_asset(const std::string& rel_path, std::vector<uint8_t>& out) const;

    // Read any raw entry by exact zip path (e.g. "lib/x86/libgameDSO.so").
    bool read_entry(const std::string& zip_path, std::vector<uint8_t>& out) const;

    // Parse Android resources.arsc and return the list of `raw` resource zip paths
    // indexed by R.raw entry index (e.g. 0 -> "res/Db9.mp3", 68 -> "res/LZ1.mp3").
    std::vector<std::string> parse_raw_resource_paths() const;

    // Save-directory helpers
    std::string resolve_save_path(const std::string& name) const;
    bool save_file_exists(const std::string& name) const;
    bool read_save_file(const std::string& name, std::vector<uint8_t>& out) const;
    bool write_save_file(const std::string& name, const uint8_t* data, size_t size) const;

private:
    struct ZipEntry {
        uint16_t method = 0;
        uint32_t compressed_size = 0;
        uint32_t uncompressed_size = 0;
        uint32_t local_header_offset = 0;
    };

    std::string apk_path_;
    std::string save_dir_;
    std::vector<uint8_t> apk_bytes_;
    std::unordered_map<std::string, ZipEntry> entries_;

    const ZipEntry* find_entry(const std::string& zip_path) const;
};

} // namespace zen
