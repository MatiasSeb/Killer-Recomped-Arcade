#include "disk.h"
#include "content/fsutil.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

static bool read_file_prefix(const std::string& path, std::vector<uint8_t>& out, size_t n, uint64_t* size) {
    FILE* f = fopen_u(path_from_utf8(path), "rb");
    if (!f) return false;
    _fseeki64(f, 0, SEEK_END);
    *size = (uint64_t)_ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
    out.resize((size_t)std::min<uint64_t>(n, *size));
    size_t got = fread(out.data(), 1, out.size(), f);
    fclose(f);
    out.resize(got);
    return true;
}

bool Disk::probe(const std::string& path, uint64_t* data_off, DiskGeometry* geo, uint64_t* file_size, std::string* err) {
    std::vector<uint8_t> head;
    if (!read_file_prefix(path, head, 64, file_size)) { if (err) *err = "no se pudo abrir " + path; return false; }
    *data_off = 0;
    *geo = DiskGeometry{};
    if (head.size() >= 3 && head[0] == 'A' && head[1] == 'G' && head[2] == ' ') {
        // Cabecera Ultra64: "AG c h s\n"
        size_t nl = 0;
        while (nl < head.size() && head[nl] != '\n') ++nl;
        if (nl >= head.size()) { if (err) *err = "cabecera AG sin fin de línea"; return false; }
        std::string line((const char*)head.data(), nl);
        unsigned c = 0, h = 0, s = 0;
        if (sscanf(line.c_str(), "AG %u %u %u", &c, &h, &s) == 3) { geo->cyls = c; geo->heads = h; geo->spt = s; }
        *data_off = nl + 1;
    } else if (head.size() >= 8 && memcmp(head.data(), "MComprHD", 8) == 0) {
        if (err) *err = "es un CHD comprimido: conviértelo con 'chdman extracthd -i kinst.chd -o kinst.raw'";
        return false;
    }
    uint64_t bytes = *file_size - *data_off;
    uint64_t sectors = bytes / 512;
    if (geo->cyls == 0) {
        // Crudo sin geometría: la del Seagate ST9150AG que MAME reporta para KI (419/13/47).
        geo->cyls = 419; geo->heads = 13; geo->spt = 47;
        if ((uint64_t)geo->cyls * geo->heads * geo->spt > sectors) {
            geo->heads = 16; geo->spt = 63; geo->cyls = (uint32_t)(sectors / (16 * 63));
        }
    }
    return true;
}

bool Disk::open(const std::string& path, const std::string& overlay_path, std::string* err) {
    uint64_t size = 0;
    if (!probe(path, &data_offset_, &geo_, &size, err)) return false;
    FILE* f = fopen_u(path_from_utf8(path), "rb");
    if (!f) { if (err) *err = "no se pudo abrir " + path; return false; }
    uint64_t bytes = size - data_offset_;
    sector_count_ = (uint32_t)(bytes / 512);
    data_.resize((size_t)sector_count_ * 512);
    _fseeki64(f, (long long)data_offset_, SEEK_SET);
    size_t got = fread(data_.data(), 1, data_.size(), f);
    fclose(f);
    if (got != data_.size()) { if (err) *err = "lectura incompleta de la imagen"; return false; }

    // etiqueta legible del sector 0
    for (int i = 0; i < 512 && data_.size() >= 512; ++i) {
        char ch = (char)data_[i];
        if (ch == 0) break;
        if (ch == '\n') { if (!label_.empty() && label_.back() != ' ') label_ += " | "; continue; }
        if (ch >= 32 && ch < 127) { if (!(ch == ' ' && (label_.empty() || label_.back() == ' '))) label_ += ch; }
    }

    overlay_path_ = overlay_path;
    if (!overlay_path_.empty()) {
        if (FILE* o = fopen_u(path_from_utf8(overlay_path_), "rb")) {
            char magic[8];
            if (fread(magic, 1, 8, o) == 8 && memcmp(magic, "KI1OVL01", 8) == 0) {
                uint32_t lba;
                std::vector<uint8_t> buf(512);
                while (fread(&lba, 4, 1, o) == 1 && fread(buf.data(), 1, 512, o) == 512) overlay_[lba] = buf;
            }
            fclose(o);
        }
    }
    return true;
}

bool Disk::read(uint32_t lba, uint8_t* out) const {
    if (lba >= sector_count_) return false;
    auto it = overlay_.find(lba);
    if (it != overlay_.end()) memcpy(out, it->second.data(), 512);
    else memcpy(out, &data_[(size_t)lba * 512], 512);
    return true;
}

bool Disk::write(uint32_t lba, const uint8_t* in) {
    if (lba >= sector_count_) return false;
    overlay_[lba].assign(in, in + 512);
    ++overlay_gen_;
    overlay_dirty_ = true;
    return true;
}

bool Disk::flush_overlay() {
    if (!overlay_dirty_ || overlay_path_.empty()) return true;
    // a un .tmp y luego encima: si el programa se cierra a mitad, el overlay anterior sigue entero
    std::string tmp = overlay_path_ + ".tmp";
    FILE* o = fopen_u(path_from_utf8(tmp), "wb");
    if (!o) return false;
    bool ok = fwrite("KI1OVL01", 1, 8, o) == 8;
    for (auto& kv : overlay_) ok = ok && fwrite(&kv.first, 4, 1, o) == 1 && fwrite(kv.second.data(), 1, 512, o) == 512;
    ok = fclose(o) == 0 && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(path_from_utf8(tmp), path_from_utf8(overlay_path_), ec);
    if (!ok || ec) { std::filesystem::remove(path_from_utf8(tmp), ec); return false; }
    overlay_dirty_ = false;
    return true;
}
