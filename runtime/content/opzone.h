// opzone.h — la "zona de operador" del disco (auditorías, récords, ajustes) y la huella online.
//
// La placa real y el kinst.chd de MAME solo difieren en LBA 2-18, que es donde el juego escribe
// sus datos de operador; desde LBA 19 los datos del juego son idénticos (KI1_RECOMP.md §6).
// En red, la huella excluye esa zona y el anfitrión le envía la suya al invitado.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Disk;

struct LbaRange { uint32_t first, last; };
extern const std::span<const LbaRange> kOperatorRanges;
size_t operator_blob_bytes();

// Huella de contenido para el online: ROM + disco (sin la zona de operador) + ROMs de sonido + build.
uint64_t content_hash_of(std::span<const uint8_t> rom, std::span<const uint8_t> disk, std::span<const uint8_t> dcs,
                         uint32_t abi, uint32_t rec_count, const char* rec_source);

// Sectores de la zona de operador tal como los lee el juego (con el overlay aplicado), en orden.
std::vector<uint8_t> operator_blob(const Disk& d);
// Los escribe como overlay en memoria. false si el tamaño no es operator_blob_bytes().
bool apply_operator_blob(Disk& d, const std::vector<uint8_t>& blob);
