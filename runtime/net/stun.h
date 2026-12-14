// stun.h — preguntar a un servidor STUN público (RFC 5389) qué IP:puerto ve de nuestro socket UDP.
// Esa es la dirección que el rival usa para la perforación de NAT.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

constexpr uint32_t kStunCookie = 0x2112A442u;

// Binding Request (20 bytes) con el id de transacción dado.
std::vector<uint8_t> stun_binding_request(const uint8_t txid[12]);
// ¿Parece un mensaje STUN? (para no confundirlo con paquetes del juego)
bool stun_looks_like(const uint8_t* p, size_t n);
// Binding Success Response con ese id: lee XOR-MAPPED-ADDRESS (o MAPPED-ADDRESS de servidores
// antiguos). ip en orden de máquina.
bool stun_parse_response(const uint8_t* p, size_t n, const uint8_t txid[12], uint32_t* ip, uint16_t* port);
