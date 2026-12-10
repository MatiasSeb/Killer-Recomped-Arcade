// Pruebas de los hallazgos de la revisión final del hito 1.
#include "test_main.h"
#include "content/chd_reader.h"
#include "content/library.h"
#include "content/scan.h"
#include "content/zip_reader.h"
#include <cstring>
#include <fstream>

namespace fs = std::filesystem;

static void be32(std::vector<uint8_t>& v, size_t at, uint32_t x) { for (int i = 0; i < 4; ++i) v[at + i] = (uint8_t)(x >> (24 - 8 * i)); }
static void be64(std::vector<uint8_t>& v, size_t at, uint64_t x) { for (int i = 0; i < 8; ++i) v[at + i] = (uint8_t)(x >> (56 - 8 * i)); }

// CHD v4 sin compresión cuyo totalhunks (4 x 512) excede logicalbytes (512).
TEST(chd_v4_hunks_exceed_logical_is_error) {
    const uint32_t hunks = 4, hb = 512;
    const size_t hdr = 108, map = hunks * 16, cookie = 16, data0 = hdr + map + cookie;
    std::vector<uint8_t> f(data0 + hunks * hb, 0);
    memcpy(f.data(), "MComprHD", 8);
    be32(f, 8, hdr); be32(f, 12, 4); be32(f, 16, 0); be32(f, 20, 0);
    be32(f, 24, hunks); be64(f, 28, 512); be64(f, 36, 0); be32(f, 44, hb);
    for (uint32_t i = 0; i < hunks; ++i) {
        size_t e = hdr + i * 16;
        be64(f, e, data0 + (uint64_t)i * hb);
        f[e + 12] = (uint8_t)(hb >> 8); f[e + 13] = (uint8_t)hb;   // longitud 512 (16 bits bajos, BE)
        f[e + 15] = 2 | 0x10;                                      // sin comprimir, sin CRC
    }
    memcpy(&f[hdr + map], "EndOfListCookie", 16);
    fs::path p = kt::temp_dir("chd_v4") / "malo.chd";
    std::ofstream(p, std::ios::binary).write((const char*)f.data(), f.size());
    std::vector<uint8_t> out; std::string err;
    CHECK(!chd_extract(p, out, &err));
    CHECK(err.find("inconsistente") != std::string::npos);
}

static fs::path damaged_chd(const std::string& dirname) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path dir = kt::temp_dir(dirname);
    ZipReader z; std::string err;
    if (!z.open(cd / "kinst-chd.zip", &err)) throw std::runtime_error(err);
    fs::path p = dir / "roto.chd";
    if (!z.extract_to_file(0, p, &err)) throw std::runtime_error(err);
    std::fstream f(p, std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(40 * 1024 * 1024);
    std::vector<char> zero(4096, 0);
    f.write(zero.data(), zero.size());
    return p;
}

TEST(install_keeps_roms_when_disk_fails) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path bad = damaged_chd("bad_disk");
    fs::path data = kt::temp_dir("lib_bad_disk");
    Library lib; std::string err;
    CHECK(!install(scan({cd / "kinst.zip", bad}), data, &lib, &err));
    CHECK(err.find("roto.chd") != std::string::npos);      // el error nombra el archivo de la persona
    Library back;
    CHECK(load_library(data, &back, &err));                 // las ROMs quedaron registradas
    CHECK(back.program_revision == "L1.5d" && back.sound_crc.size() == 8 && back.disk_sha1.empty());
}

TEST(overlay_kept_when_new_disk_write_fails) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path d = kt::env_dir("KI_TEST_DUMPS");
    fs::path data = kt::temp_dir("lib_write_fail");
    Library lib; std::string err;
    CHECK(install(scan({d}), data, &lib, &err));
    std::ofstream(lib.overlay(), std::ios::binary) << "ajustes";
    fs::create_directories(data / "disk" / "ki.raw.tmp");   // la escritura del disco nuevo fallará
    CHECK(!install(scan({cd}), data, &lib, &err));
    CHECK(fs::exists(data / "disk" / "ki.ovl"));            // los ajustes siguen donde estaban
}
