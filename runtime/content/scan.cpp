// scan.cpp — recorre carpetas, zips y archivos sueltos y clasifica cada pieza por su contenido.
#include "scan.h"
#include "chd_reader.h"
#include "fsutil.h"
#include "hash.h"
#include "zip_reader.h"
#include "ui/strings.h"
#include <algorithm>
#include <cstring>
#include <set>

namespace fs = std::filesystem;

namespace {
constexpr uint64_t kRomBytes = 524288;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}
bool ends_with(const std::string& s, const char* suf) {
    size_t n = strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

struct Scanner {
    ScanResult r;
    std::set<uint32_t> unknown_seen;

    void rom(uint32_t crc, Found from) {
        const KnownRom* k = find_rom_by_crc(crc);
        if (!k) {
            if (unknown_seen.insert(crc).second) r.unknown_512k.push_back(from.where);
            return;
        }
        if (k->part == Part::Program) {
            bool seen = false;
            for (auto& h : r.programs) seen = seen || h.rom == k;
            if (!seen) r.programs.push_back(RomHit{k, from});
            if (!r.program) { r.program = RomHit{k, from}; return; }
            if (r.program->rom == k) return;   // el mismo, repetido
            const KnownRom* keep = r.program->rom->tested || !k->tested ? r.program->rom : k;
            if (keep == k) r.program = RomHit{k, from};
            r.issues.push_back({from.where, fmt(S::IssueTwoPrograms, keep->revision)});
            return;
        }
        r.sound.try_emplace(k->part, RomHit{k, from});
    }

    void disk(DiskHit d) {
        if (!r.disk) { r.disk = d; return; }
        // Varios discos: se prefiere uno reconocido; si no, el primero. Iguales: nada que decir.
        if (!d.raw_sha1.empty() && d.raw_sha1 == r.disk->raw_sha1) return;
        if (!r.disk->known && d.known) r.disk = d;
    }

    void chd_header(const ChdInfo& info, Found from) {
        if (info.logical_bytes != kDiskBytes) {
            r.issues.push_back({from.where, tr(S::IssueNotKiChd)});
            return;
        }
        DiskHit d{DiskFormat::Chd, from, 0, info.raw_sha1, find_disk_by_sha1(info.raw_sha1)};
        disk(d);
    }

    void zip(const fs::path& p) {
        ZipReader z; std::string err;
        if (!z.open(p, &err)) { r.issues.push_back({path_to_utf8(p), err}); return; }
        std::string zname = path_to_utf8(p.filename());
        for (size_t i = 0; i < z.entries().size(); ++i) {
            const ZipEntry& e = z.entries()[i];
            Found from{zname + " \xe2\x80\xba " + e.name, p, e.name};
            if (e.size == kRomBytes) { rom(e.crc, from); continue; }
            if (ends_with(lower(e.name), ".chd")) {
                std::vector<uint8_t> head;
                ChdInfo info;
                if (!z.read_prefix(i, 128, head, &err) || !chd_probe_memory(head.data(), head.size(), e.size, &info, &err)) {
                    r.issues.push_back({from.where, err});
                    continue;
                }
                chd_header(info, from);
            }
        }
    }

    void file(const fs::path& p) {
        std::error_code ec;
        uint64_t size = fs::file_size(p, ec);
        if (ec) return;
        std::string where = path_to_utf8(p);
        FILE* f = fopen_u(p, "rb");
        if (!f) { r.issues.push_back({where, tr(S::IssueCantOpen)}); return; }
        uint8_t head[128] = {};
        size_t got = fread(head, 1, sizeof head, f);
        if (size == kRomBytes) {
            std::vector<uint8_t> d(kRomBytes);
            memcpy(d.data(), head, got);
            size_t rest = fread(d.data() + got, 1, kRomBytes - got, f);
            fclose(f);
            if (got + rest != kRomBytes) { r.issues.push_back({where, tr(S::IssueShortRead)}); return; }
            rom(crc32(d.data(), d.size()), Found{where, p, ""});
            return;
        }
        fclose(f);
        if (got >= 4 && memcmp(head, "PK\x03\x04", 4) == 0) { zip(p); return; }
        if (got >= 8 && memcmp(head, "MComprHD", 8) == 0) {
            ChdInfo info; std::string err;
            if (!chd_probe_memory(head, got, size, &info, &err)) { r.issues.push_back({where, err}); return; }
            chd_header(info, Found{where, p, ""});
            return;
        }
        if (size == kDiskBytes) { disk(DiskHit{DiskFormat::Raw, Found{where, p, ""}, 0, "", nullptr}); return; }
        if (got >= 3 && memcmp(head, "AG ", 3) == 0) {
            size_t nl = 0;
            while (nl < got && head[nl] != '\n') ++nl;
            if (nl < got && size - (nl + 1) == kDiskBytes)
                disk(DiskHit{DiskFormat::Ultra64Img, Found{where, p, ""}, nl + 1, "", nullptr});
        }
    }

    const std::atomic<bool>* cancel = nullptr;
    bool cancelled() const { return cancel && cancel->load(); }

    void input(const fs::path& p) {
        std::error_code ec;
        if (cancelled()) return;
        if (!fs::exists(p, ec)) { r.issues.push_back({path_to_utf8(p), tr(S::IssueMissing)}); return; }
        if (!fs::is_directory(p, ec)) { file(p); return; }
        fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end && !cancelled(); it.increment(ec)) {
            std::error_code fe;   // un archivo que no se puede consultar no corta el recorrido
            if (it->is_regular_file(fe)) file(it->path());
        }
        if (ec) r.issues.push_back({path_to_utf8(p), fmt(S::IssueWalk, ec.message())});
    }
};
}  // namespace

std::vector<Part> ScanResult::missing() const {
    std::vector<Part> m;
    if (!program) m.push_back(Part::Program);
    for (Part p : {Part::U10, Part::U11, Part::U12, Part::U13, Part::U33, Part::U34, Part::U35, Part::U36})
        if (!sound.count(p)) m.push_back(p);
    return m;
}

ScanResult scan(const std::vector<fs::path>& inputs, const std::atomic<bool>* cancel) {
    Scanner s;
    s.cancel = cancel;
    for (auto& p : inputs) s.input(p);
    return s.r;
}
