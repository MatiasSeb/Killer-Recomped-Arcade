#include "net/stun.h"
#include <cstring>

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

std::vector<uint8_t> stun_binding_request(const uint8_t txid[12]) {
    std::vector<uint8_t> m(20, 0);
    m[0] = 0x00; m[1] = 0x01;                          // Binding Request, sin atributos
    m[4] = 0x21; m[5] = 0x12; m[6] = 0xA4; m[7] = 0x42;
    memcpy(&m[8], txid, 12);
    return m;
}

bool stun_looks_like(const uint8_t* p, size_t n) {
    return n >= 20 && (p[0] & 0xC0) == 0 && rd32(p + 4) == kStunCookie && (rd16(p + 2) & 3) == 0;
}

bool stun_parse_response(const uint8_t* p, size_t n, const uint8_t txid[12], uint32_t* ip, uint16_t* port) {
    if (!stun_looks_like(p, n) || rd16(p) != 0x0101 || memcmp(p + 8, txid, 12) != 0) return false;
    size_t len = rd16(p + 2);
    if (20 + len > n) return false;
    bool have_plain = false;
    uint32_t plain_ip = 0;
    uint16_t plain_port = 0;
    for (size_t off = 20; off + 4 <= 20 + len;) {
        uint16_t type = rd16(p + off), alen = rd16(p + off + 2);
        const uint8_t* v = p + off + 4;
        if (off + 4 + alen > 20 + len) return false;
        if ((type == 0x0020 || type == 0x0001) && alen >= 8 && v[1] == 0x01) {        // familia IPv4
            uint16_t pt = rd16(v + 2);
            uint32_t a = rd32(v + 4);
            if (type == 0x0020) {                       // XOR-MAPPED-ADDRESS
                *port = pt ^ (uint16_t)(kStunCookie >> 16);
                *ip = a ^ kStunCookie;
                return true;
            }
            have_plain = true; plain_ip = a; plain_port = pt;
        }
        off += 4 + ((alen + 3u) & ~3u);
    }
    if (have_plain) { *ip = plain_ip; *port = plain_port; return true; }
    return false;
}
