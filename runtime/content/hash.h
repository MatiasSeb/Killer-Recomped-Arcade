// hash.h — huellas para reconocer volcados: CRC32 (como MAME) y SHA1 (como los CHD).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

uint32_t crc32(const uint8_t* d, size_t n, uint32_t crc = 0);

class Sha1 {
public:
    Sha1();
    void update(const uint8_t* d, size_t n);
    std::array<uint8_t, 20> final();
private:
    void block(const uint8_t* p);
    uint32_t h_[5];
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

std::string to_hex(std::span<const uint8_t> d);
