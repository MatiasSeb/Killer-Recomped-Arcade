// library.cpp — instala y lee la carpeta de datos.
#include "library.h"
#include "chd_reader.h"
#include "fsutil.h"
#include "hash.h"
#include "zip_reader.h"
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
    if (!f) { *err = "no se pudo escribir " + path_to_utf8(p); return false; }
    size_t w = fwrite(d, 1, n, f);
    if (fclose(f) != 0 || w != n) { *err = "no se pudo escribir " + path_to_utf8(p) + " (¿disco lleno?)"; return false; }
    return true;
}

// Escribe a .tmp y renombra encima: una importación cortada no deja archivos a medias.
bool write_atomic(const fs::path& p, const uint8_t* d, size_t n, std::string* err) {
    fs::path tmp = p; tmp += ".tmp";
    if (!write_file(tmp, d, n, err)) return false;
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) { *err = "no se pudo reemplazar " + path_to_utf8(p) + ": " + ec.message(); return false; }
    return true;
}

bool read_found(const Found& f, uint64_t offset, uint64_t size, std::vector<uint8_t>& out, std::string* err) {
    if (!f.entry.empty()) {
        ZipReader z;
        if (!z.open(f.container, err)) return false;
        for (size_t i = 0; i < z.entries().size(); ++i)
            if (z.entries()[i].name == f.entry) return z.extract(i, out, err);
        *err = f.where + ": ya no está en el zip";
        return false;
    }
    FILE* fp = fopen_u(f.container, "rb");
    if (!fp) { *err = "no se pudo abrir " + f.where; return false; }
    out.resize((size_t)size);
    _fseeki64(fp, (long long)offset, SEEK_SET);
    size_t got = fread(out.data(), 1, out.size(), fp);
    fclose(fp);
    if (got != out.size()) { *err = f.where + ": no se pudo leer entero"; return false; }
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
    if (!f) { *err = "no hay biblioteca en " + path_to_utf8(data_dir) + ": usa ki_tool import"; return false; }
    uint8_t buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) raw.insert(raw.end(), buf, buf + n);
    fclose(f);
    json j = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("format", 0) != 1) {
        *err = path_to_utf8(p) + " está dañado: vuelve a importar con ki_tool import";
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
    if (!s.program && s.sound.empty() && !s.disk) { *err = "no se encontró ninguna pieza de Killer Instinct"; return false; }
    std::error_code ec;
    for (const char* sub : {"roms", "disk", "config", "saves"}) {
        fs::create_directories(data_dir / sub, ec);
        if (ec) { *err = "no se pudo crear " + path_to_utf8(data_dir / sub) + ": " + ec.message(); return false; }
    }

    Library lib;
    std::string ignore;
    if (!load_library(data_dir, &lib, &ignore)) lib = Library{};
    lib.root = data_dir;

    auto copy_rom = [&](const RomHit& h) -> bool {
        std::vector<uint8_t> d;
        if (!read_found(h.from, 0, 524288, d, err)) return false;
        if (d.size() != 524288 || crc32(d.data(), d.size()) != h.rom->crc) { *err = h.from.where + ": cambió o está dañado"; return false; }
        return write_atomic(data_dir / "roms" / part_file(h.rom->part), d.data(), d.size(), err);
    };
    if (progress) progress("roms", 0);
    if (s.program) {
        if (!copy_rom(*s.program)) return false;
        lib.program_revision = s.program->rom->revision;
        lib.program_tested = s.program->rom->tested;
        lib.program_crc = hex32(s.program->rom->crc);
    }
    for (int i = 0; i < kSoundParts; ++i) {
        auto it = s.sound.find(kSoundPartsList[i]);
        if (it == s.sound.end()) continue;
        if (!copy_rom(it->second)) return false;
        lib.sound_crc[kSoundKeys[i]] = hex32(it->second.rom->crc);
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
            *err = s.disk->from.where + ": no parece el disco de Killer Instinct";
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
            if (ec) { *err = "no se pudo apartar " + path_to_utf8(lib.overlay()) + ": " + ec.message(); return false; }
        }
        const KnownDisk* k = find_disk_by_sha1(sha);
        lib.disk_sha1 = sha;
        lib.disk_origin = k ? k->origin : "desconocido (no verificado)";
    }

    if (!save()) return false;
    *out = lib;
    return true;
}
