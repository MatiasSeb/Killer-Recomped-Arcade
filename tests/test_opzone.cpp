#include "test_main.h"
#include "content/library.h"
#include "content/opzone.h"
#include "content/scan.h"
#include "disk.h"
#include <cstring>

namespace fs = std::filesystem;

static Disk open_disk(const char* env, const char* name) {
    static std::map<std::string, fs::path> cache;
    fs::path src = kt::env_dir(env);
    if (!cache.count(name)) {
        Library lib; std::string err;
        fs::path data = kt::temp_dir(std::string("op_") + name);
        if (!install(scan({src}), data, &lib, &err)) throw std::runtime_error(err);
        cache[name] = lib.disk();
    }
    Disk d; std::string err;
    if (!d.open(cache[name].string(), "", &err)) throw std::runtime_error(err);
    return d;
}

static uint64_t hash_of(const Disk& d) {
    std::vector<uint8_t> rom(16, 1), dcs(16, 2);
    return content_hash_of(rom, d.raw(), dcs, 1, 0, nullptr);
}

TEST(operator_zone_is_lba_2_to_18) {
    CHECK(kOperatorRanges.size() == 1);
    CHECK(kOperatorRanges[0].first == 2 && kOperatorRanges[0].last == 18);
    CHECK(operator_blob_bytes() == 17 * 512);
}

TEST(hash_ignores_operator) {
    Disk board = open_disk("KI_TEST_DUMPS", "board");
    Disk mame = open_disk("KI_TEST_CD", "mame");
    CHECK(hash_of(board) == hash_of(mame));
}

TEST(hash_sees_game_data) {
    Disk mame = open_disk("KI_TEST_CD", "mame");
    uint64_t before = hash_of(mame);
    std::vector<uint8_t> raw = mame.raw();
    std::vector<uint8_t> rom(16, 1), dcs(16, 2);
    raw[19 * 512 + 7] ^= 0x40;   // primer sector de datos del juego
    CHECK(content_hash_of(rom, raw, dcs, 1, 0, nullptr) != before);
    raw[19 * 512 + 7] ^= 0x40;
    raw[10 * 512 + 3] ^= 0x40;   // zona de operador: no cuenta
    CHECK(content_hash_of(rom, raw, dcs, 1, 0, nullptr) == before);
}

TEST(apply_blob_makes_disks_read_equal) {
    Disk board = open_disk("KI_TEST_DUMPS", "board");
    Disk mame = open_disk("KI_TEST_CD", "mame");
    std::vector<uint8_t> blob = operator_blob(board);
    CHECK(blob.size() == operator_blob_bytes());
    CHECK(apply_operator_blob(mame, blob));
    CHECK(operator_blob(mame) == blob);
    uint8_t a[512], b[512];
    bool same = true;
    for (uint32_t l = 0; l < 64 && same; ++l) { board.read(l, a); mame.read(l, b); same = !memcmp(a, b, 512); }
    CHECK(same);
    CHECK(!apply_operator_blob(mame, std::vector<uint8_t>(100)));   // tamaño equivocado: rechazado
}
