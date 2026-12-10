#include "test_main.h"
#include "content/chd_reader.h"
#include "content/hash.h"
#include "content/zip_reader.h"
#include <fstream>

namespace fs = std::filesystem;
static const char* kMameRawSha1 = "a37a2c5e52ea936a715210d237874dd573bb002f";

// Extrae kinst.chd de kinst-chd.zip una sola vez por ejecución.
static fs::path mame_chd() {
    static fs::path cached;
    if (!cached.empty()) return cached;
    fs::path cd = kt::env_dir("KI_TEST_CD");
    ZipReader z; std::string err;
    if (!z.open(cd / "kinst-chd.zip", &err)) throw std::runtime_error("no abre kinst-chd.zip: " + err);
    fs::path out = kt::temp_dir("chd") / "kinst.chd";
    for (size_t i = 0; i < z.entries().size(); ++i)
        if (z.entries()[i].name == "kinst.chd" && z.extract_to_file(i, out, &err)) cached = out;
    if (cached.empty()) throw std::runtime_error("no extrae kinst.chd: " + err);
    return cached;
}

TEST(zip_lists_mame_set) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    ZipReader z; std::string err;
    CHECK(z.open(cd / "kinst.zip", &err));
    CHECK(z.entries().size() == 9);
    bool found = false;
    for (size_t i = 0; i < z.entries().size(); ++i) {
        auto& e = z.entries()[i];
        if (e.name != "ki-l15d.u98") continue;
        found = true;
        CHECK(e.size == 524288);
        CHECK(e.crc == 0x7b65ca3du);
        std::vector<uint8_t> d;
        CHECK(z.extract(i, d, &err));
        CHECK(crc32(d.data(), d.size()) == 0x7b65ca3du);
    }
    CHECK(found);
}

TEST(chd_probe_header) {
    ChdInfo info; std::string err;
    CHECK(chd_probe(mame_chd(), &info, &err));
    CHECK(info.version == 5);
    CHECK(info.logical_bytes == 131076608ull);
    CHECK(info.raw_sha1 == kMameRawSha1);
}

TEST(chd_extract_matches_sha1) {
    std::vector<uint8_t> raw; std::string err;
    double last = 0;
    CHECK(chd_extract(mame_chd(), raw, &err, [&](double p) { last = p; }));
    CHECK(raw.size() == 131076608ull);
    CHECK(last == 1.0);
}

TEST(chd_corrupt_is_error) {
    fs::path bad = kt::temp_dir("chd_bad") / "bad.chd";
    fs::copy_file(mame_chd(), bad);
    {
        std::fstream f(bad, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(40 * 1024 * 1024);
        std::vector<char> zero(4096, 0);
        f.write(zero.data(), zero.size());
    }
    std::vector<uint8_t> raw; std::string err;
    CHECK(!chd_extract(bad, raw, &err));
    CHECK(!err.empty());
}

TEST(zip_truncated_is_error) {
    fs::path cd = kt::env_dir("KI_TEST_CD");
    fs::path cut = kt::temp_dir("zip_cut") / "cortado.zip";
    {
        std::ifstream in(cd / "kinst.zip", std::ios::binary);
        std::vector<char> buf(fs::file_size(cd / "kinst.zip") / 2);
        in.read(buf.data(), buf.size());
        std::ofstream(cut, std::ios::binary).write(buf.data(), buf.size());
    }
    ZipReader z; std::string err;
    CHECK(!z.open(cut, &err));
    CHECK(err.find("cortado.zip") != std::string::npos);
}

TEST(not_a_zip) {
    fs::path t = kt::temp_dir("notzip") / "texto.zip";
    std::ofstream(t) << "hola, no soy un zip\n";
    ZipReader z; std::string err;
    CHECK(!z.open(t, &err));
}
