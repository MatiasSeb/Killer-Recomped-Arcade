// known.h — piezas conocidas de Killer Instinct 1 (CRC32 de MAME src/mame/rare/kinst.cpp).
#pragma once
#include <cstdint>
#include <string>
#include "ui/strings.h"

enum class Part { Program, U10, U11, U12, U13, U33, U34, U35, U36 };
constexpr int kSoundParts = 8;

struct KnownRom { Part part; const char* mame_name; const char* revision; bool tested; uint32_t crc; };
const KnownRom* find_rom_by_crc(uint32_t crc);
const char* part_file(Part p);      // "u98.bin", "u10.bin", ...
std::string part_label(Part p);     // texto para la persona: "Programa (U98)", "Sonido U10", ... (idioma actual)

constexpr uint64_t kDiskBytes = 131076608ull;   // 256009 sectores de 512
struct KnownDisk { const char* sha1; const char* origin; S origin_text; };   // origin: fijo (library.json); origin_text: para mostrar
const KnownDisk* find_disk_by_sha1(const std::string& hex);
