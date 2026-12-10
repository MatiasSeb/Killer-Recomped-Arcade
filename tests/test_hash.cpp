#include "test_main.h"
#include "content/hash.h"
#include "content/known.h"
#include <cstring>

TEST(crc32_vector) {
    CHECK(crc32((const uint8_t*)"123456789", 9) == 0xCBF43926u);
}

static std::string sha1_of(const std::string& s) {
    Sha1 h; h.update((const uint8_t*)s.data(), s.size());
    auto d = h.final();
    return to_hex(d);
}

TEST(sha1_vectors) {
    CHECK(sha1_of("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1_of("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    Sha1 h; std::string chunk(1000, 'a');
    for (int i = 0; i < 1000; ++i) h.update((const uint8_t*)chunk.data(), chunk.size());
    auto d = h.final();
    CHECK(to_hex(d) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST(known_table) {
    auto p = find_rom_by_crc(0x7b65ca3d);
    CHECK(p && p->part == Part::Program && p->tested && std::string(p->revision) == "L1.5d");
    auto o = find_rom_by_crc(0xafedb75f);
    CHECK(o && !o->tested);
    auto u = find_rom_by_crc(0x0577bb60);
    CHECK(u && u->part == Part::U36);
    CHECK(find_rom_by_crc(0x12345678) == nullptr);
    CHECK(find_disk_by_sha1("a37a2c5e52ea936a715210d237874dd573bb002f") != nullptr);
    CHECK(std::string(part_file(Part::Program)) == "u98.bin");
    CHECK(std::string(part_file(Part::U33)) == "u33.bin");
}
