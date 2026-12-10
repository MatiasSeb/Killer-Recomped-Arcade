// ki_tool.cpp — utilidades para los volcados del usuario (no modifica nada).
//
//   ki_tool verify  <carpeta_dumps>          verifica ROM U98, ROMs de sonido e imagen de disco (CRC32 de MAME)
//   ki_tool info    <imagen>                 cabecera, geometría y etiqueta del disco
//   ki_tool extract <imagen> <salida.raw>    sectores crudos (sin cabecera Ultra64), como 'chdman extracthd'
//   ki_tool disasm  <archivo> <base_hex> [inicio_hex] [n]   desensambla MIPS LE
//   ki_tool sector  <imagen> <lba> [n]       volcado hexadecimal de sectores
//   ki_tool import  <fuentes>... [--data d]  reconoce los volcados y los copia a la carpeta de datos
//   ki_tool diskdiff <a> <b> [--ranges-only] sectores distintos entre dos discos (img, raw, chd, carpeta de datos)
#include "../common/mips.h"
#include "../runtime/disk.h"
#include "../runtime/content/hash.h"
#include "../runtime/content/known.h"
#include "../runtime/content/fsutil.h"
#include "../runtime/content/library.h"
#include "../runtime/content/scan.h"
#include "../runtime/content/chd_reader.h"
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;


static bool read_file(const fs::path& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.string().c_str(), "rb");
    if (!f) return false;
    _fseeki64(f, 0, SEEK_END); long long n = _ftelli64(f); _fseeki64(f, 0, SEEK_SET);
    out.resize((size_t)n);
    size_t got = fread(out.data(), 1, out.size(), f);
    fclose(f);
    return got == out.size();
}


static int cmd_verify(const fs::path& root) {
    int ok = 0, unknown = 0, bad = 0;
    bool have_rom = false, have_disk = false;
    int dcs = 0;
    std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator(root, ec)) {
        if (!e.is_regular_file()) continue;
        uint64_t sz = e.file_size();
        std::string name = e.path().filename().string();
        if (sz == 0x80000) {
            std::vector<uint8_t> d;
            if (!read_file(e.path(), d)) continue;
            uint32_t crc = crc32(d.data(), d.size());
            const KnownRom* hit = nullptr;
            hit = find_rom_by_crc(crc);
            if (hit) {
                printf("  OK   %-14s CRC %08x = %s (%s)\n", name.c_str(), crc, hit->mame_name, (part_label(hit->part) + " " + hit->revision).c_str());
                ++ok;
                if (hit->part == Part::Program) have_rom = true; else ++dcs;
            } else {
                printf("  ??   %-14s CRC %08x no coincide con ninguna ROM de KI1 conocida\n", name.c_str(), crc);
                ++unknown;
            }
        } else if (sz > 100u * 1024 * 1024) {
            uint64_t off = 0, fsz = 0; DiskGeometry g; std::string err;
            if (Disk::probe(e.path().string(), &off, &g, &fsz, &err)) {
                Disk d;
                if (d.open(e.path().string(), "", &err)) {
                    std::vector<uint8_t> s(512);
                    uint32_t crc = 0;
                    for (uint32_t l = 0; l < d.sectors(); ++l) { d.read(l, s.data()); crc = crc32(s.data(), 512, crc); }
                    printf("  DISK %s: %u sectores (%.1f MB), datos desde el byte %llu, geometría %u/%u/%u\n"
                           "       etiqueta: %s\n       CRC32 de los sectores: %08x\n",
                           name.c_str(), d.sectors(), d.sectors() / 2048.0, (unsigned long long)off, g.cyls, g.heads, g.spt,
                           d.label().c_str(), crc);
                    if (d.label().find("Killer Instinct") != std::string::npos && d.label().find("Instinct 2") == std::string::npos)
                        have_disk = true;
                }
            } else {
                printf("  ??   %s: %s\n", name.c_str(), err.c_str());
                ++bad;
            }
        }
    }
    printf("\nResumen: %d ROMs reconocidas, %d desconocidas. ROM de programa: %s. ROMs DCS: %d/8. Disco KI1: %s\n",
           ok, unknown, have_rom ? "sí" : "NO", dcs, have_disk ? "sí" : "NO");
    return (have_rom && have_disk) ? 0 : 1;
}

static int cmd_info(const std::string& path) {
    Disk d; std::string err;
    if (!d.open(path, "", &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    printf("sectores: %u (%.1f MB)\ndatos desde el byte: %llu\ngeometría: %u cilindros, %u cabezas, %u sectores/pista (%u sectores)\n"
           "etiqueta sector 0: %s\n",
           d.sectors(), d.sectors() / 2048.0, (unsigned long long)d.data_offset(), d.geometry().cyls, d.geometry().heads,
           d.geometry().spt, d.geometry().cyls * d.geometry().heads * d.geometry().spt, d.label().c_str());
    return 0;
}

static int cmd_extract(const std::string& in, const std::string& out) {
    Disk d; std::string err;
    if (!d.open(in, "", &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    FILE* f = fopen(out.c_str(), "wb");
    if (!f) { fprintf(stderr, "no se pudo crear %s\n", out.c_str()); return 1; }
    std::vector<uint8_t> s(512);
    for (uint32_t l = 0; l < d.sectors(); ++l) { d.read(l, s.data()); fwrite(s.data(), 1, 512, f); }
    fclose(f);
    printf("%u sectores escritos en %s\n", d.sectors(), out.c_str());
    return 0;
}

static int cmd_disasm(const std::string& path, uint32_t base, uint32_t start, uint32_t n) {
    std::vector<uint8_t> d;
    if (!read_file(path, d)) { fprintf(stderr, "no se pudo leer %s\n", path.c_str()); return 1; }
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t a = start + i * 4, off = a - base;
        if (off + 4 > d.size()) break;
        uint32_t w; memcpy(&w, &d[off], 4);
        printf("%08x: %08x  %s\n", a, w, mips::disasm(a, w).c_str());
    }
    return 0;
}

static int cmd_sector(const std::string& path, uint32_t lba, uint32_t n) {
    Disk d; std::string err;
    if (!d.open(path, "", &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::vector<uint8_t> s(512);
    for (uint32_t k = 0; k < n; ++k) {
        if (!d.read(lba + k, s.data())) break;
        printf("-- LBA %u\n", lba + k);
        for (int i = 0; i < 512; i += 16) {
            printf("%03x: ", i);
            for (int j = 0; j < 16; ++j) printf("%02x ", s[i + j]);
            printf(" ");
            for (int j = 0; j < 16; ++j) putchar(s[i + j] >= 32 && s[i + j] < 127 ? s[i + j] : '.');
            printf("\n");
        }
    }
    return 0;
}

// ------------------------------------------------------------------ diskdiff
// Disco como sectores crudos desde .img/.raw, .chd o una carpeta de datos.
static bool load_raw_disk(const fs::path& p, std::vector<uint8_t>& out, std::string* err) {
    std::error_code ec;
    if (fs::is_directory(p, ec)) {
        Library lib;
        if (!load_library(p, &lib, err)) return false;
        return read_file(lib.disk(), out) || (*err = "no se pudo leer " + path_to_utf8(lib.disk()), false);
    }
    ChdInfo info;
    std::string ignore;
    if (chd_probe(p, &info, &ignore)) return chd_extract(p, out, err);
    uint64_t off = 0, size = 0; DiskGeometry geo;
    if (!Disk::probe(p.string(), &off, &geo, &size, err)) return false;
    if (!read_file(p, out)) { *err = "no se pudo leer " + p.string(); return false; }
    out.erase(out.begin(), out.begin() + (ptrdiff_t)off);
    return true;
}

static void hexline(const uint8_t* d, int n) {
    for (int i = 0; i < n; ++i) printf("%02x%s", d[i], i % 16 == 15 ? "" : " ");
    printf("  |");
    for (int i = 0; i < n; ++i) putchar(d[i] >= 32 && d[i] < 127 ? d[i] : '.');
    printf("|\n");
}

static int cmd_diskdiff(const fs::path& a, const fs::path& b, bool ranges_only) {
    std::vector<uint8_t> da, db; std::string err;
    if (!load_raw_disk(a, da, &err) || !load_raw_disk(b, db, &err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (da.size() != db.size()) printf("AVISO: tamaños distintos (%zu vs %zu); se compara lo común\n", da.size(), db.size());
    uint32_t n = (uint32_t)(std::min(da.size(), db.size()) / 512), total = 0;
    for (uint32_t l = 0; l < n;) {
        if (!memcmp(&da[(size_t)l * 512], &db[(size_t)l * 512], 512)) { ++l; continue; }
        uint32_t s = l;
        while (l < n && memcmp(&da[(size_t)l * 512], &db[(size_t)l * 512], 512)) ++l;
        total += l - s;
        if (ranges_only) { printf("%u-%u\n", s, l - 1); continue; }
        printf("LBA %u-%u (%u sectores)\n", s, l - 1, l - s);
        for (int row = 0; row < 4; ++row) {
            printf("  A +%02x ", row * 16); hexline(&da[(size_t)s * 512 + row * 16], 16);
            printf("  B +%02x ", row * 16); hexline(&db[(size_t)s * 512 + row * 16], 16);
        }
    }
    if (!ranges_only) printf("Total: %u sectores distintos de %u\n", total, n);
    return 0;
}

// ------------------------------------------------------------------ import
// Argumentos como rutas Unicode (en Windows argv viene en la página de códigos ANSI).
static std::vector<fs::path> path_args(int argc, char** argv) {
    std::vector<fs::path> v;
    for (auto& s : utf8_args(argc, argv)) v.push_back(path_from_utf8(s));
    return v;
}

static int cmd_import(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::vector<fs::path> args = path_args(argc, argv), sources;
    fs::path data;
    for (size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--data" && i + 1 < args.size()) data = args[++i];
        else sources.push_back(args[i]);
    }
    if (sources.empty()) { fprintf(stderr, "uso: ki_tool import <carpeta|zip|chd|img>... [--data <carpeta>]\n"); return 1; }
    if (data.empty()) data = default_data_dir(exe_dir());

    printf("Examinando...\n");
    ScanResult s = scan(sources);
    auto line = [](bool ok, const std::string& what, const std::string& detail) {
        printf("  [%s] %-16s %s\n", ok ? " OK " : "FALTA", what.c_str(), detail.c_str());
    };
    if (s.program) line(true, part_label(Part::Program).c_str(), std::string("versión ") + s.program->rom->revision +
                        (s.program->rom->tested ? "" : " (no probada)") + "  <- " + s.program->from.where);
    for (Part p : s.missing()) line(false, part_label(p).c_str(), std::string("suele llamarse ") + (p == Part::Program ? "ki-l15d.u98" : std::string(part_file(p)).substr(0, 3) + "-l1"));
    int nsound = (int)s.sound.size();
    if (nsound) line(nsound == kSoundParts, "Sonido", std::to_string(nsound) + " de " + std::to_string(kSoundParts) + " ROMs");
    if (s.disk) line(true, "Disco", std::string(s.disk->known ? s.disk->known->origin : "reconocido por tamaño") + "  <- " + s.disk->from.where);
    else line(false, "Disco", "kinst.chd, ki.img o un .raw de 131076608 bytes");
    for (auto& u : s.unknown_512k) printf("  [ ?? ] archivo de 512 KB que no es de KI1: %s\n", u.c_str());
    for (auto& i : s.issues) printf("  [AVISO] %s: %s\n", i.where.c_str(), i.message.c_str());

    Library lib; std::string err;
    printf("Copiando a %s ...\n", path_to_utf8(data).c_str());
    if (!install(s, data, &lib, &err)) { fprintf(stderr, "Error: %s\n", err.c_str()); return 1; }
    if (lib.complete()) {
        printf("Listo: %s\n  programa %s, disco: %s\n", path_to_utf8(data).c_str(), lib.program_revision.c_str(), disk_origin_text(lib).c_str());
        return 0;
    }
    std::string falta;
    if (lib.program_crc.empty()) falta += " programa";
    if (lib.sound_crc.size() != (size_t)kSoundParts) falta += " sonido";
    if (lib.disk_sha1.empty()) falta += " disco";
    printf("Faltan:%s (lo encontrado ya quedó guardado; importa lo que falta cuando lo tengas)\n", falta.c_str());
    return 2;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "uso:\n  ki_tool verify <carpeta>\n  ki_tool info <imagen>\n  ki_tool extract <imagen> <out.raw>\n"
                        "  ki_tool disasm <archivo> <base_hex> [inicio_hex] [n]\n  ki_tool sector <imagen> <lba> [n]\n"
                        "  ki_tool import <carpeta|zip|chd|img>... [--data <carpeta>]\n"
                        "  ki_tool diskdiff <a> <b> [--ranges-only]   (img, raw, chd o carpeta de datos)\n");
        return 1;
    }
    std::string cmd = argv[1];
    if (cmd == "import") return cmd_import(argc, argv);
    if (cmd == "diskdiff" && argc >= 4) return cmd_diskdiff(fs::path(argv[2]), fs::path(argv[3]), argc >= 5 && std::string(argv[4]) == "--ranges-only");
    if (cmd == "verify") return cmd_verify(argv[2]);
    if (cmd == "info") return cmd_info(argv[2]);
    if (cmd == "extract" && argc >= 4) return cmd_extract(argv[2], argv[3]);
    if (cmd == "disasm" && argc >= 4) {
        uint32_t base = (uint32_t)strtoul(argv[3], nullptr, 16);
        uint32_t start = argc >= 5 ? (uint32_t)strtoul(argv[4], nullptr, 16) : base;
        uint32_t n = argc >= 6 ? (uint32_t)strtoul(argv[5], nullptr, 0) : 64;
        return cmd_disasm(argv[2], base, start, n);
    }
    if (cmd == "sector") return cmd_sector(argv[2], (uint32_t)strtoul(argv[3], nullptr, 0), argc >= 5 ? (uint32_t)atoi(argv[4]) : 1);
    fprintf(stderr, "comando desconocido\n");
    return 1;
}
