// library.cpp — instala y lee la carpeta de datos.
#include "library.h"
#include "chd_reader.h"
#include "fsutil.h"
#include "hash.h"
#include "zip_reader.h"
#include "ui/strings.h"
#include <cstring>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
const char* kSoundKeys[] = {"u10", "u11", "u12", "u13", "u33", "u34", "u35", "u36"};
const Part kSoundPartsList[] = {Part::U10, Part::U11, Part::U12, Part::U13, Part::U33, Part::U34, Part::U35, Part::U36};

std::string hex32(uint32_t v) { char b[9]; snprintf(b, sizeof b, "%08x", v); return b; }

bool write_file(const fs::path& p, const uint8_t* d, size_t n, std::string* err) {
    FILE* f = fopen_u(p, "wb");
    if (!f) { *err = fmt(S::ErrWrite, path_to_utf8(p)); return false; }
    size_t w = fwrite(d, 1, n, f);
    if (fclose(f) != 0 || w != n) { *err = fmt(S::ErrDiskFull, path_to_utf8(p)); return false; }
    return true;
}

// Escribe a .tmp y renombra encima: una importación cortada no deja archivos a medias.
bool write_atomic(const fs::path& p, const uint8_t* d, size_t n, std::string* err) {
    fs::path tmp = p; tmp += ".tmp";
    if (!write_file(tmp, d, n, err)) return false;
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) { *err = fmt(S::ErrReplace, path_to_utf8(p)) + ": " + ec.message(); return false; }
    return true;
}

bool read_found(const Found& f, uint64_t offset, uint64_t size, std::vector<uint8_t>& out, std::string* err) {
    if (!f.entry.empty()) {
        ZipReader z;
        if (!z.open(f.container, err)) return false;
        for (size_t i = 0; i < z.entries().size(); ++i)
            if (z.entries()[i].name == f.entry) return z.extract(i, out, err);
        *err = fmt(S::ErrGoneFromZip, f.where);
        return false;
    }
    FILE* fp = fopen_u(f.container, "rb");
    if (!fp) { *err = fmt(S::ErrOpen, f.where); return false; }
    out.resize((size_t)size);
    _fseeki64(fp, (long long)offset, SEEK_SET);
    size_t got = fread(out.data(), 1, out.size(), fp);
    fclose(fp);
    if (got != out.size()) { *err = fmt(S::ErrReadAll, f.where); return false; }
    return true;
}

bool read_disk(const DiskHit& d, const fs::path& data_dir, std::vector<uint8_t>& out, std::string* err,
               const std::function<void(const char*, double)>& progress) {
    auto prog = [&](double p) { if (progress) progress("disco", p); };
    if (d.format != DiskFormat::Chd) {
        prog(0);
        bool ok = read_found(d.from, d.data_offset, kDiskBytes, out, err);
        prog(1);
        return ok;
    }
    if (d.from.entry.empty()) return chd_extract(d.from.container, out, err, prog);
    // CHD dentro de un zip: se saca a un temporal en la carpeta de datos y se borra al terminar.
    fs::path tmp = data_dir / "disk" / "import.chd.tmp";
    ZipReader z;
    if (!z.open(d.from.container, err)) return false;
    bool ok = false;
    for (size_t i = 0; i < z.entries().size(); ++i)
        if (z.entries()[i].name == d.from.entry) { ok = z.extract_to_file(i, tmp, err); break; }
    if (ok) ok = chd_extract(tmp, out, err, prog);
    std::error_code ec;
    fs::remove(tmp, ec);
    return ok;
}

json to_json(const Library& l) {
    json j;
    j["format"] = 1;
    j["content_version"] = l.content_version;
    if (!l.program_crc.empty()) j["program"] = {{"revision", l.program_revision}, {"tested", l.program_tested}, {"crc", l.program_crc}};
    j["programs"] = json::array();
    for (auto& p : l.programs) j["programs"].push_back({{"revision", p.revision}, {"tested", p.tested}, {"crc", p.crc}});
    j["sound"] = json::object();
    for (auto& [k, v] : l.sound_crc) j["sound"][k] = v;
    if (!l.disk_sha1.empty()) j["disk"] = {{"origin", l.disk_origin}, {"sha1", l.disk_sha1}};
    return j;
}
}  // namespace

std::vector<fs::path> Library::sound() const {
    std::vector<fs::path> v;
    for (int i = 0; i < kSoundParts; ++i)
        if (sound_crc.count(kSoundKeys[i])) v.push_back(root / "roms" / part_file(kSoundPartsList[i]));
    return v;
}

fs::path default_data_dir(const fs::path& exe_dir) {
    std::error_code ec;
    if (fs::exists(exe_dir / "portable.txt", ec)) return exe_dir / "data";
#ifdef _WIN32
    if (const wchar_t* la = _wgetenv(L"LOCALAPPDATA")) return fs::path(la) / "KI1Recomp";
#endif
    if (const char* h = getenv("HOME")) return fs::path(h) / ".local" / "share" / "KI1Recomp";
    return exe_dir / "data";
}

bool load_library(const fs::path& data_dir, Library* out, std::string* err) {
    fs::path p = data_dir / "library.json";
    std::vector<uint8_t> raw;
    FILE* f = fopen_u(p, "rb");
    if (!f) { *err = fmt(S::ErrNoLibrary, path_to_utf8(data_dir)); return false; }
    uint8_t buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) raw.insert(raw.end(), buf, buf + n);
    fclose(f);
    json j = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", 0) != 1) {
        *err = fmt(S::ErrDamagedLibrary, path_to_utf8(p));
        return false;
    }
    Library l;
    l.root = data_dir;
    l.content_version = j.value("content_version", 1ull);
    if (j.contains("program")) {
        auto& pj = j["program"];
        l.program_revision = pj.value("revision", "");
        l.program_tested = pj.value("tested", false);
        l.program_crc = pj.value("crc", "");
    }
    if (j.contains("programs") && j["programs"].is_array())
        for (auto& pj : j["programs"])
            if (pj.is_object()) l.programs.push_back({pj.value("revision", ""), pj.value("tested", false), pj.value("crc", "")});
    // bibliotecas de antes (sin "programs"): la versión activa es la única disponible
    bool have_active = false;
    for (auto& p : l.programs) have_active = have_active || p.crc == l.program_crc;
    if (!have_active && !l.program_crc.empty()) l.programs.insert(l.programs.begin(), {l.program_revision, l.program_tested, l.program_crc});
    if (j.contains("sound") && j["sound"].is_object())
        for (auto& [k, v] : j["sound"].items()) if (v.is_string()) l.sound_crc[k] = v.get<std::string>();
    if (j.contains("disk")) {
        l.disk_origin = j["disk"].value("origin", "");
        l.disk_sha1 = j["disk"].value("sha1", "");
    }
    *out = l;
    return true;
}

bool install(const ScanResult& s, const fs::path& data_dir, Library* out, std::string* err,
             std::function<void(const char*, double)> progress) {
    if (!s.program && s.sound.empty() && !s.disk) { *err = tr(S::ErrNoPieces); return false; }
    std::error_code ec;
    for (const char* sub : {"roms", "roms/programs", "disk", "config", "saves"}) {
        fs::create_directories(data_dir / sub, ec);
        if (ec) { *err = fmt(S::ErrCreate, path_to_utf8(data_dir / sub)) + ": " + ec.message(); return false; }
    }

    Library lib;
    std::string ignore;
    if (!load_library(data_dir, &lib, &ignore)) lib = Library{};
    lib.root = data_dir;

    auto read_rom = [&](const RomHit& h, std::vector<uint8_t>& d) -> bool {
        if (!read_found(h.from, 0, 524288, d, err)) return false;
        if (d.size() != 524288 || crc32(d.data(), d.size()) != h.rom->crc) { *err = fmt(S::ErrChanged, h.from.where); return false; }
        return true;
    };
    auto copy_rom = [&](const RomHit& h) -> bool {
        std::vector<uint8_t> d;
        return read_rom(h, d) && write_atomic(data_dir / "roms" / part_file(h.rom->part), d.data(), d.size(), err);
    };
    auto add_program = [&](const KnownRom* k) {
        for (auto& p : lib.programs) if (p.crc == hex32(k->crc)) return;
        lib.programs.push_back({k->revision, k->tested, hex32(k->crc)});
    };
    if (progress) progress("roms", 0);
    // Cada versión del programa queda guardada aparte para poder cambiar de una a otra después.
    for (auto& h : s.programs) {
        std::vector<uint8_t> d;
        if (!read_rom(h, d) || !write_atomic(data_dir / "roms" / "programs" / (hex32(h.rom->crc) + ".bin"), d.data(), d.size(), err)) return false;
        add_program(h.rom);
    }
    // Las ROMs de sonido van antes que el programa: si una falla, u98.bin sigue siendo la que
    // dice library.json.
    for (int i = 0; i < kSoundParts; ++i) {
        auto it = s.sound.find(kSoundPartsList[i]);
        if (it == s.sound.end()) continue;
        if (!copy_rom(it->second)) return false;
        lib.sound_crc[kSoundKeys[i]] = hex32(it->second.rom->crc);
    }
    if (s.program) {
        // la versión que estaba activa se conserva entre las disponibles
        if (!lib.program_crc.empty() && fs::exists(lib.rom(), ec) && !fs::exists(data_dir / "roms" / "programs" / (lib.program_crc + ".bin"), ec)) {
            fs::copy_file(lib.rom(), data_dir / "roms" / "programs" / (lib.program_crc + ".bin"), ec);
            if (ec) { *err = fmt(S::ErrCreate, lib.program_crc + ".bin") + ": " + ec.message(); return false; }
        }
        if (!copy_rom(*s.program)) return false;
        add_program(s.program->rom);
        lib.program_revision = s.program->rom->revision;
        lib.program_tested = s.program->rom->tested;
        lib.program_crc = hex32(s.program->rom->crc);
    }
    if (progress) progress("roms", 1);

    // Lo ya copiado queda registrado aunque el disco falle después (importación parcial).
    auto save = [&]() {
        std::string js = to_json(lib).dump(2) + "\n";
        return write_atomic(data_dir / "library.json", (const uint8_t*)js.data(), js.size(), err);
    };
    if (!save()) return false;

    if (s.disk) {
        std::vector<uint8_t> raw;
        if (!read_disk(*s.disk, data_dir, raw, err, progress)) {
            if (err->find(s.disk->from.where) == std::string::npos) *err = s.disk->from.where + ": " + *err;
            return false;
        }
        if (raw.size() != kDiskBytes || memcmp(raw.data(), "Killer Instinct", 15) != 0) {
            *err = fmt(S::ErrNotKiDisk, s.disk->from.where);
            return false;
        }
        Sha1 h; h.update(raw.data(), raw.size());
        std::string sha = to_hex(h.final());
        bool new_disk = !lib.disk_sha1.empty() && sha != lib.disk_sha1;
        if (!write_atomic(lib.disk(), raw.data(), raw.size(), err)) return false;
        // Los ajustes del juego (overlay) eran del disco anterior: se apartan solo con el nuevo ya escrito.
        if (new_disk && fs::exists(lib.overlay(), ec)) {
            fs::path bak = data_dir / "disk" / "ki.ovl.bak";
            fs::remove(bak, ec);
            fs::rename(lib.overlay(), bak, ec);
            if (ec) { *err = fmt(S::ErrSetAside, path_to_utf8(lib.overlay())) + ": " + ec.message(); return false; }
        }
        const KnownDisk* k = find_disk_by_sha1(sha);
        lib.disk_sha1 = sha;
        lib.disk_origin = k ? k->origin : "";     // vacío = no reconocido (se muestra traducido)
    }

    if (!save()) return false;
    *out = lib;
    return true;
}

bool select_program(const fs::path& data_dir, const std::string& crc, Library* out, std::string* err) {
    Library lib;
    if (!load_library(data_dir, &lib, err)) return false;
    const ProgramInfo* want = nullptr;
    for (auto& p : lib.programs) if (p.crc == crc) want = &p;
    if (!want) { *err = tr(S::ErrNoProgram); return false; }
    if (crc != lib.program_crc) {
        std::error_code ec;
        fs::create_directories(data_dir / "roms" / "programs", ec);
        // la activa de una biblioteca vieja todavía no tiene copia aparte
        if (!fs::exists(data_dir / "roms" / "programs" / (lib.program_crc + ".bin"), ec)) {
            fs::copy_file(lib.rom(), data_dir / "roms" / "programs" / (lib.program_crc + ".bin"), ec);
            if (ec) { *err = fmt(S::ErrCreate, lib.program_crc + ".bin") + ": " + ec.message(); return false; }
        }
        std::vector<uint8_t> d;
        FILE* f = fopen_u(data_dir / "roms" / "programs" / (crc + ".bin"), "rb");
        if (!f) { *err = tr(S::ErrNoProgram); return false; }
        d.resize(524288);
        size_t got = fread(d.data(), 1, d.size(), f);
        fclose(f);
        if (got != d.size() || hex32(crc32(d.data(), d.size())) != crc) { *err = fmt(S::ErrChanged, crc + ".bin"); return false; }
        if (!write_atomic(lib.rom(), d.data(), d.size(), err)) return false;
        lib.program_revision = want->revision;
        lib.program_tested = want->tested;
        lib.program_crc = crc;
        std::string js = to_json(lib).dump(2) + "\n";
        if (!write_atomic(data_dir / "library.json", (const uint8_t*)js.data(), js.size(), err)) return false;
    }
    *out = lib;
    return true;
}

std::string disk_origin_text(const Library& l) {
    if (const KnownDisk* k = find_disk_by_sha1(l.disk_sha1)) return tr(k->origin_text);
    return tr(S::DiskUnknownOrigin);
}
