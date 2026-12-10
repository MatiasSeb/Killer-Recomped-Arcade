#include <atomic>
#include "test_main.h"
#include "content/scan.h"
#include "content/zip_reader.h"
#include <fstream>

namespace fs = std::filesystem;

// Extrae las entradas de kinst.zip a `dir`, renombrándolas a a.bin, b.bin... salvo `skip`.
static void extract_set(const fs::path& dir, bool rename, const std::string& skip = "") {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    ZipReader z; std::string err;
    if (!z.open(cd / "kinst.zip", &err)) throw std::runtime_error(err);
    char next = 'a';
    for (size_t i = 0; i < z.entries().size(); ++i) {
        if (z.entries()[i].name == skip) continue;
        std::string name = rename ? std::string(1, next++) + ".bin" : z.entries()[i].name;
        if (!z.extract_to_file(i, dir / name, &err)) throw std::runtime_error(err);
    }
}

TEST(scan_mame_set) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    ScanResult r = scan({cd / "kinst.zip", cd / "kinst-chd.zip"});
    CHECK(r.complete());
    CHECK(r.program && std::string(r.program->rom->revision) == "L1.5d");
    CHECK(r.sound.size() == 8);
    CHECK(r.disk && r.disk->format == DiskFormat::Chd);
    CHECK(r.disk && r.disk->known && std::string(r.disk->known->origin) == "MAME kinst.chd");
    CHECK(r.issues.empty());
}

TEST(scan_board_folder) {
    fs::path d = kt::env_dir("KI_TEST_DUMPS");
    ScanResult r = scan({d});
    CHECK(r.complete());
    CHECK(r.disk && r.disk->format == DiskFormat::Ultra64Img);
    CHECK(r.disk && r.disk->data_offset == 13);
}

TEST(scan_renamed_and_accented) {
    fs::path dir = kt::temp_dir("Sebasti\xc3\xa1n \xc3\xb1") / "x";
    fs::create_directories(dir);
    extract_set(dir, true);
    ScanResult r = scan({dir.parent_path()});
    CHECK(r.program.has_value());
    CHECK(r.sound.size() == 8);
    CHECK(!r.disk);
    CHECK(!r.complete());
}

TEST(scan_duplicates_ok) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path dir = kt::temp_dir("dups");
    extract_set(dir, false);
    ScanResult r = scan({cd / "kinst.zip", dir, cd / "kinst-chd.zip"});
    CHECK(r.complete());
    CHECK(r.issues.empty());
}

TEST(scan_missing_one) {
    fs::path dir = kt::temp_dir("missing");
    extract_set(dir, false, "u33-l1");
    ScanResult r = scan({dir});
    CHECK(!r.complete());
    CHECK(r.missing() == std::vector<Part>{Part::U33});   // missing() = solo ROMs; el disco se mira en r.disk
    CHECK(!r.disk);
}

TEST(scan_unknown_512k) {
    fs::path dir = kt::temp_dir("unknown");
    std::vector<char> zero(524288, 0);
    std::ofstream(dir / "ceros.bin", std::ios::binary).write(zero.data(), zero.size());
    ScanResult r = scan({dir});
    CHECK(r.unknown_512k.size() == 1);
    CHECK(!r.program);
}

TEST(scan_corrupt_zip_continues) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path cut = kt::temp_dir("cut") / "roto.zip";
    {
        std::ifstream in(cd / "kinst.zip", std::ios::binary);
        std::vector<char> buf(fs::file_size(cd / "kinst.zip") / 2);
        in.read(buf.data(), buf.size());
        std::ofstream(cut, std::ios::binary).write(buf.data(), buf.size());
    }
    ScanResult r = scan({cut, cd / "kinst.zip"});
    CHECK(r.issues.size() == 1);
    CHECK(r.program.has_value());
}

TEST(scan_missing_path_is_issue) {
    ScanResult r = scan({kt::temp_dir("nada") / "no_existe.zip"});
    CHECK(r.issues.size() == 1);
}

TEST(scan_cancelled_stops) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    std::atomic<bool> cancel{true};
    ScanResult r = scan({cd}, &cancel);
    CHECK(!r.program && r.sound.empty() && !r.disk);
}
