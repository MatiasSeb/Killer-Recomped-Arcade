#include "test_main.h"
#include "content/fsutil.h"
#include "content/hash.h"
#include "content/library.h"
#include "content/scan.h"
#include <fstream>

namespace fs = std::filesystem;
static const char* kMameSha1 = "a37a2c5e52ea936a715210d237874dd573bb002f";
static const char* kBoardSha1 = "c867000d5d5fccf5e40f7f2ff4376f9f9460252c";

static std::string sha1_file(const fs::path& p) {
    FILE* f = fopen_u(p, "rb");
    if (!f) return "";
    Sha1 h; std::vector<uint8_t> buf(1 << 20); size_t n;
    while ((n = fread(buf.data(), 1, buf.size(), f)) > 0) h.update(buf.data(), n);
    fclose(f);
    return to_hex(h.final());
}

static Library install_ok(const std::vector<fs::path>& src, const fs::path& data) {
    Library lib; std::string err;
    if (!install(scan(src), data, &lib, &err)) throw std::runtime_error("install: " + err);
    return lib;
}

TEST(install_from_mame) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("lib_mame");
    Library lib = install_ok({cd}, data);
    CHECK(lib.complete());
    CHECK(fs::file_size(data / "roms" / "u98.bin") == 524288);
    for (const char* n : {"u10", "u11", "u12", "u13", "u33", "u34", "u35", "u36"})
        CHECK(fs::exists(data / "roms" / (std::string(n) + ".bin")));
    CHECK(fs::file_size(lib.disk()) == 131076608ull);
    CHECK(sha1_file(lib.disk()) == kMameSha1);
    CHECK(lib.program_revision == "L1.5d" && lib.program_tested);
    CHECK(lib.disk_origin == "MAME kinst.chd");
    Library back; std::string err;
    CHECK(load_library(data, &back, &err));
    CHECK(back.program_revision == lib.program_revision && back.disk_sha1 == lib.disk_sha1 && back.complete());
    CHECK(back.sound().size() == 8);
}

TEST(install_board_equals_extract) {
    fs::path d = kt::env_dir("KI_TEST_DUMPS");
    fs::path data = kt::temp_dir("lib_board");
    Library lib = install_ok({d}, data);
    CHECK(lib.disk_sha1 == kBoardSha1);
    CHECK(sha1_file(lib.disk()) == kBoardSha1);
}

TEST(reinstall_keeps_overlay) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("lib_reinstall");
    Library lib = install_ok({cd}, data);
    std::ofstream(lib.overlay(), std::ios::binary) << "overlay de prueba";
    install_ok({cd}, data);
    CHECK(fs::exists(lib.overlay()) && fs::file_size(lib.overlay()) == 17);
}

TEST(disk_change_backs_up_overlay) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path d = kt::env_dir("KI_TEST_DUMPS");
    fs::path data = kt::temp_dir("lib_swap");
    Library lib = install_ok({d}, data);
    std::ofstream(lib.overlay(), std::ios::binary) << "x";
    install_ok({cd}, data);
    CHECK(!fs::exists(lib.overlay()));
    CHECK(fs::exists(data / "disk" / "ki.ovl.bak"));
}

TEST(partial_then_complete) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path data = kt::temp_dir("lib_partial");
    Library a = install_ok({cd / "kinst.zip"}, data);
    CHECK(!a.complete());
    CHECK(a.disk_sha1.empty());
    Library mid; std::string err;
    CHECK(load_library(data, &mid, &err));
    CHECK(mid.program_revision == "L1.5d");
    Library b = install_ok({cd / "kinst-chd.zip"}, data);
    CHECK(b.complete());
    CHECK(b.program_revision == "L1.5d");
}

TEST(install_nothing_found_fails) {
    fs::path data = kt::temp_dir("lib_empty");
    Library lib; std::string err;
    CHECK(!install(scan({kt::temp_dir("vacio")}), data, &lib, &err));
    CHECK(!err.empty());
}

TEST(load_missing_library_fails) {
    Library lib; std::string err;
    CHECK(!load_library(kt::temp_dir("sin_lib"), &lib, &err));
    CHECK(err.find("ki_tool import") != std::string::npos);
}

TEST(portable_dir) {
    fs::path tmp = kt::temp_dir("portable");
    std::ofstream(tmp / "portable.txt") << "";
    CHECK(default_data_dir(tmp) == tmp / "data");
    fs::path tmp2 = kt::temp_dir("noportable");
    CHECK(default_data_dir(tmp2).filename() == "KI1Recomp");
}

// 512 KB cuyos últimos 4 bytes se ajustan para dar el CRC32 pedido: así se prueba el cambio de
// versión del programa sin tener esos volcados.
static std::vector<uint8_t> forge_rom(uint32_t want, uint8_t fill) {
    std::vector<uint8_t> d(524288, fill);
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; }
    uint8_t inv[256];
    for (int i = 0; i < 256; ++i) inv[table[i] >> 24] = (uint8_t)i;
    uint32_t state = crc32(d.data(), d.size() - 4) ^ 0xFFFFFFFFu;   // registro antes de los 4 bytes
    uint32_t r = want ^ 0xFFFFFFFFu;
    for (int i = 0; i < 4; ++i) { uint8_t idx = inv[r >> 24]; r = ((r ^ table[idx]) << 8) | idx; }
    r ^= state;
    for (int i = 0; i < 4; ++i) d[d.size() - 4 + i] = (uint8_t)(r >> (8 * i));
    return d;
}

TEST(forge_rom_hits_crc) {
    CHECK(crc32(forge_rom(0xafedb75fu, 1).data(), 524288) == 0xafedb75fu);
    CHECK(crc32(forge_rom(0x65f7ea31u, 7).data(), 524288) == 0x65f7ea31u);
}

TEST(program_revisions_switch) {
    fs::path src = kt::temp_dir("revs_src"), data = kt::temp_dir("revs_data");
    auto put = [&](const char* name, uint32_t crc, uint8_t fill) {
        auto d = forge_rom(crc, fill);
        std::ofstream(src / name, std::ios::binary).write((const char*)d.data(), (std::streamsize)d.size());
    };
    put("ki-l14.u98", 0xafedb75fu, 1);     // L1.4
    put("ki-l13.u98", 0x65f7ea31u, 2);     // L1.3
    Library lib = install_ok({src}, data);
    CHECK(lib.programs.size() == 2);
    CHECK(!lib.program_crc.empty());
    std::string other = lib.program_crc == "afedb75f" ? "65f7ea31" : "afedb75f";
    Library after; std::string err;
    CHECK(select_program(data, other, &after, &err));
    CHECK(after.program_crc == other);
    CHECK(after.program_revision == (other == "afedb75f" ? "L1.4" : "L1.3"));
    std::vector<uint8_t> u98(524288);
    FILE* f = fopen_u(data / "roms" / "u98.bin", "rb");
    CHECK(f && fread(u98.data(), 1, u98.size(), f) == u98.size());
    if (f) fclose(f);
    char hex[9]; snprintf(hex, sizeof hex, "%08x", crc32(u98.data(), u98.size()));
    CHECK(other == hex);
    Library re; CHECK(load_library(data, &re, &err));
    CHECK(re.program_crc == other && re.programs.size() == 2);
    CHECK(!select_program(data, "12345678", &after, &err));
}

TEST(old_library_lists_active_program) {
    fs::path data = kt::temp_dir("revs_old");
    std::ofstream(data / "library.json") << R"({"format":1,"program":{"revision":"L1.5d","tested":true,"crc":"7b65ca3d"},"sound":{}})";
    Library lib; std::string err;
    CHECK(load_library(data, &lib, &err));
    CHECK(lib.programs.size() == 1 && lib.programs[0].crc == "7b65ca3d");
}
