#include "zen/apk_vfs.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sys/stat.h>
#include <zlib.h>

namespace zen {

namespace {

uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void ensure_dir_recursive(const std::string& path) {
    if (path.empty()) return;
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur.push_back(path[i]);
        if (path[i] == '/' && cur.size() > 1) {
            mkdir(cur.c_str(), 0755);
        }
    }
    mkdir(path.c_str(), 0755);
}

} // namespace

bool ApkVfs::open_apk(const std::string& apk_path) {
    apk_path_ = apk_path;
    apk_bytes_.clear();
    entries_.clear();

    std::ifstream f(apk_path, std::ios::binary | std::ios::ate);
    if (!f) {
        std::fprintf(stderr, "[ApkVfs] Failed to open APK: %s\n", apk_path.c_str());
        return false;
    }
    std::streamsize sz = f.tellg();
    if (sz < 22) return false;
    apk_bytes_.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(apk_bytes_.data()), sz)) {
        return false;
    }

    // Locate End of Central Directory (EOCD) signature 0x06054b50
    const size_t min_eocd = (apk_bytes_.size() > 65557) ? apk_bytes_.size() - 65557 : 0;
    size_t eocd_pos = std::string::npos;
    for (size_t i = apk_bytes_.size() - 22; ; --i) {
        if (rd32(&apk_bytes_[i]) == 0x06054b50u) {
            eocd_pos = i;
            break;
        }
        if (i == min_eocd) break;
    }
    if (eocd_pos == std::string::npos) {
        std::fprintf(stderr, "[ApkVfs] EOCD not found in %s\n", apk_path.c_str());
        return false;
    }

    uint16_t total_entries = rd16(&apk_bytes_[eocd_pos + 10]);
    uint32_t cd_offset = rd32(&apk_bytes_[eocd_pos + 16]);

    size_t pos = cd_offset;
    entries_.reserve(total_entries);
    for (uint16_t i = 0; i < total_entries; ++i) {
        if (pos + 46 > apk_bytes_.size() || rd32(&apk_bytes_[pos]) != 0x02014b50u) {
            break;
        }
        ZipEntry e;
        e.method = rd16(&apk_bytes_[pos + 10]);
        e.compressed_size = rd32(&apk_bytes_[pos + 20]);
        e.uncompressed_size = rd32(&apk_bytes_[pos + 24]);
        uint16_t name_len = rd16(&apk_bytes_[pos + 28]);
        uint16_t extra_len = rd16(&apk_bytes_[pos + 30]);
        uint16_t comment_len = rd16(&apk_bytes_[pos + 32]);
        e.local_header_offset = rd32(&apk_bytes_[pos + 42]);

        if (pos + 46 + name_len > apk_bytes_.size()) break;
        std::string name(reinterpret_cast<const char*>(&apk_bytes_[pos + 46]), name_len);
        entries_.emplace(std::move(name), e);
        pos += 46 + name_len + extra_len + comment_len;
    }

    std::fprintf(stderr, "[ApkVfs] Opened %s (%zu zip entries)\n", apk_path.c_str(), entries_.size());
    return !entries_.empty();
}

void ApkVfs::set_save_dir(const std::string& save_dir) {
    save_dir_ = save_dir;
    ensure_dir_recursive(save_dir_);
}

const ApkVfs::ZipEntry* ApkVfs::find_entry(const std::string& zip_path) const {
    auto direct = entries_.find(zip_path);
    if (direct != entries_.end()) return &direct->second;

    std::string norm = zip_path;
    for (char& c : norm) {
        if (c == '\\') c = '/';
    }
    size_t pos;
    while ((pos = norm.find("//")) != std::string::npos) norm.erase(pos, 1);
    while (norm.rfind("./", 0) == 0) norm.erase(0, 2);

    auto it = entries_.find(norm);
    return (it != entries_.end()) ? &it->second : nullptr;
}

bool ApkVfs::asset_exists(const std::string& rel_path) const {
    return asset_size(rel_path) > 0;
}

uint32_t ApkVfs::asset_size(const std::string& rel_path) const {
    if (const ZipEntry* e = find_entry(rel_path)) return e->uncompressed_size;
    std::string cleaned = rel_path;
    while (!cleaned.empty() && cleaned[0] == '/') cleaned.erase(0, 1);
    if (const ZipEntry* e = find_entry("assets/" + cleaned)) return e->uncompressed_size;
    return 0;
}

bool ApkVfs::read_entry(const std::string& zip_path, std::vector<uint8_t>& out) const {
    const ZipEntry* e = find_entry(zip_path);
    if (!e) return false;

    const size_t lh = e->local_header_offset;
    if (lh + 30 > apk_bytes_.size() || rd32(&apk_bytes_[lh]) != 0x04034b50u) {
        return false;
    }
    uint16_t name_len = rd16(&apk_bytes_[lh + 26]);
    uint16_t extra_len = rd16(&apk_bytes_[lh + 28]);
    size_t data_off = lh + 30 + name_len + extra_len;
    if (data_off + e->compressed_size > apk_bytes_.size()) return false;

    const uint8_t* src = &apk_bytes_[data_off];
    out.resize(e->uncompressed_size);

    if (e->method == 0) {
        std::memcpy(out.data(), src, e->uncompressed_size);
        return true;
    } else if (e->method == 8) {
        z_stream zs{};
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
        zs.next_in = const_cast<Bytef*>(src);
        zs.avail_in = e->compressed_size;
        zs.next_out = out.data();
        zs.avail_out = e->uncompressed_size;
        int ret = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        return (ret == Z_STREAM_END || (ret == Z_OK && zs.avail_out == 0));
    }
    return false;
}

bool ApkVfs::read_asset(const std::string& rel_path, std::vector<uint8_t>& out) const {
    if (read_entry(rel_path, out)) return true;
    std::string cleaned = rel_path;
    while (!cleaned.empty() && cleaned[0] == '/') cleaned.erase(0, 1);
    return read_entry("assets/" + cleaned, out);
}

std::vector<std::string> ApkVfs::parse_raw_resource_paths() const {
    std::vector<std::string> result;
    std::vector<uint8_t> arsc;
    if (!read_entry("resources.arsc", arsc) || arsc.size() < 28) {
        return result;
    }

    auto read_string_pool = [&](size_t off, std::vector<std::string>& out, size_t& next_off) -> bool {
        if (off + 28 > arsc.size()) return false;
        uint16_t hdr_sz = rd16(&arsc[off + 2]);
        uint32_t sz = rd32(&arsc[off + 4]);
        if (off + sz > arsc.size()) return false;
        uint32_t str_cnt = rd32(&arsc[off + 8]);
        uint32_t flags = rd32(&arsc[off + 16]);
        uint32_t str_start = rd32(&arsc[off + 20]);
        bool is_utf8 = (flags & (1u << 8)) != 0;

        out.clear();
        out.reserve(str_cnt);
        for (uint32_t i = 0; i < str_cnt; ++i) {
            size_t idx_off = off + hdr_sz + i * 4;
            if (idx_off + 4 > arsc.size()) break;
            uint32_t so = rd32(&arsc[idx_off]);
            size_t p = off + str_start + so;
            if (p >= arsc.size()) {
                out.emplace_back();
                continue;
            }
            if (is_utf8) {
                p += (arsc[p] & 0x80) ? 2 : 1;
                if (p < arsc.size()) p += (arsc[p] & 0x80) ? 2 : 1;
                size_t end = p;
                while (end < arsc.size() && arsc[end] != 0) ++end;
                out.emplace_back(reinterpret_cast<const char*>(&arsc[p]), end - p);
            } else {
                if (p + 2 > arsc.size()) {
                    out.emplace_back();
                    continue;
                }
                uint16_t n = rd16(&arsc[p]);
                p += 2;
                std::string s;
                s.reserve(n);
                for (uint16_t j = 0; j < n && p + 1 < arsc.size(); ++j, p += 2) {
                    s.push_back(static_cast<char>(arsc[p]));
                }
                out.push_back(std::move(s));
            }
        }
        next_off = off + sz;
        return true;
    };

    std::vector<std::string> global_sp;
    size_t pos = 0;
    if (!read_string_pool(12, global_sp, pos)) {
        return result;
    }

    while (pos + 8 <= arsc.size()) {
        uint16_t pkg_type = rd16(&arsc[pos]);
        uint16_t pkg_hdr_sz = rd16(&arsc[pos + 2]);
        uint32_t pkg_sz = rd32(&arsc[pos + 4]);
        if (pkg_sz < 8 || pos + pkg_sz > arsc.size()) break;

        if (pkg_type == 0x0200 && pos + 284 <= arsc.size()) {
            uint32_t type_sp_off = rd32(&arsc[pos + 268]);
            std::vector<std::string> type_sp;
            size_t dummy = 0;
            if (read_string_pool(pos + type_sp_off, type_sp, dummy)) {
                size_t cur = pos + pkg_hdr_sz;
                size_t end = std::min(arsc.size(), pos + static_cast<size_t>(pkg_sz));
                while (cur + 8 <= end) {
                    uint16_t ctype = rd16(&arsc[cur]);
                    uint16_t chdr = rd16(&arsc[cur + 2]);
                    uint32_t csz = rd32(&arsc[cur + 4]);
                    if (csz < 8 || cur + csz > end) break;

                    if (ctype == 0x0201 && cur + 20 <= end) { // RES_TABLE_TYPE_TYPE
                        uint8_t tid = arsc[cur + 8];
                        if (tid >= 1 && static_cast<size_t>(tid - 1) < type_sp.size() && type_sp[tid - 1] == "raw") {
                            uint32_t ecnt = rd32(&arsc[cur + 12]);
                            uint32_t estart = rd32(&arsc[cur + 16]);
                            if (result.size() < ecnt) result.resize(ecnt);
                            for (uint32_t idx = 0; idx < ecnt; ++idx) {
                                size_t eo_pos = cur + chdr + idx * 4;
                                if (eo_pos + 4 > cur + csz) break;
                                uint32_t eoff = rd32(&arsc[eo_pos]);
                                if (eoff == 0xffffffffu) continue;
                                size_t ep = cur + estart + eoff;
                                if (ep + 16 > cur + csz) continue;
                                uint8_t val_type = arsc[ep + 11];
                                uint32_t val_data = rd32(&arsc[ep + 12]);
                                if (val_type == 3 && val_data < global_sp.size()) {
                                    result[idx] = global_sp[val_data];
                                }
                            }
                        }
                    }
                    cur += csz;
                }
            }
        }
        pos += pkg_sz;
    }
    return result;
}

std::string ApkVfs::resolve_save_path(const std::string& name) const {
    if (name.empty()) return save_dir_;
    if (name[0] == '/') return name;
    if (save_dir_.empty()) return name;
    if (save_dir_.back() == '/') return save_dir_ + name;
    return save_dir_ + "/" + name;
}

bool ApkVfs::save_file_exists(const std::string& name) const {
    std::string p = resolve_save_path(name);
    struct stat st{};
    return stat(p.c_str(), &st) == 0;
}

bool ApkVfs::read_save_file(const std::string& name, std::vector<uint8_t>& out) const {
    std::string p = resolve_save_path(name);
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    std::streamsize sz = f.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

bool ApkVfs::write_save_file(const std::string& name, const uint8_t* data, size_t size) const {
    std::string p = resolve_save_path(name);
    auto slash = p.find_last_of('/');
    if (slash != std::string::npos) {
        ensure_dir_recursive(p.substr(0, slash));
    }
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    if (size > 0 && data) {
        f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    return static_cast<bool>(f);
}

} // namespace zen
