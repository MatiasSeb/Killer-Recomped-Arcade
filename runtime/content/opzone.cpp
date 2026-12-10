// opzone.cpp — zona de operador (LBA 2-18) y huella de contenido para el online.
#include "opzone.h"
#include "../disk.h"
#include <algorithm>
#include <cstring>

static const LbaRange kRanges[] = {{2, 18}};
const std::span<const LbaRange> kOperatorRanges(kRanges);

size_t operator_blob_bytes() {
    size_t n = 0;
    for (auto& r : kOperatorRanges) n += (size_t)(r.last - r.first + 1) * 512;
    return n;
}

static bool in_zone(uint64_t lba) {
    for (auto& r : kOperatorRanges) if (lba >= r.first && lba <= r.last) return true;
    return false;
}

uint64_t content_hash_of(std::span<const uint8_t> rom, std::span<const uint8_t> disk, std::span<const uint8_t> dcs,
                         uint32_t abi, uint32_t rec_count, const char* rec_source) {
    uint64_t h = 1469598103934665603ull ^ (uint64_t)abi;
    auto mix = [&](const uint8_t* b, size_t n) {
        size_t i = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 1099511628211ull; }
        for (; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(rom.data(), rom.size());
    for (size_t off = 0; off < disk.size(); off += 512)
        if (!in_zone(off / 512)) mix(disk.data() + off, std::min<size_t>(512, disk.size() - off));
    mix(dcs.data(), dcs.size());
    mix((const uint8_t*)&rec_count, sizeof rec_count);
    if (rec_source) mix((const uint8_t*)rec_source, strlen(rec_source));
    return h;
}

std::vector<uint8_t> operator_blob(const Disk& d) {
    std::vector<uint8_t> out(operator_blob_bytes());
    size_t pos = 0;
    for (auto& r : kOperatorRanges)
        for (uint32_t l = r.first; l <= r.last; ++l, pos += 512)
            if (!d.read(l, out.data() + pos)) memset(out.data() + pos, 0, 512);
    return out;
}

bool apply_operator_blob(Disk& d, const std::vector<uint8_t>& blob) {
    if (blob.size() != operator_blob_bytes()) return false;
    size_t pos = 0;
    for (auto& r : kOperatorRanges)
        for (uint32_t l = r.first; l <= r.last; ++l, pos += 512)
            if (!d.write(l, blob.data() + pos)) return false;
    return true;
}
