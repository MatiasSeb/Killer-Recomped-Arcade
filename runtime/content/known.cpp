// known.cpp — tabla de piezas conocidas (CRC32 de MAME src/mame/rare/kinst.cpp, ROM_START(kinst)).
#include "known.h"
#include "ui/strings.h"
#include <cctype>

static const KnownRom kRoms[] = {
    {Part::Program, "ki-l15d.u98", "L1.5d", true, 0x7b65ca3d},
    {Part::Program, "ki-l14.u98", "L1.4", false, 0xafedb75f},
    {Part::Program, "ki-l13.u98", "L1.3", false, 0x65f7ea31},
    {Part::Program, "ki-p47.u98", "proto P4.7", false, 0x05e67bcb},
    {Part::Program, "ki_l15di.u98", "L1.5d AnyIDE (no oficial)", false, 0x230f55fb},
    {Part::U10, "u10-l1", "L1", true, 0xb6cc155f},
    {Part::U11, "u11-l1", "L1", true, 0x0b5e05df},
    {Part::U12, "u12-l1", "L1", true, 0xd05ce6ad},
    {Part::U13, "u13-l1", "L1", true, 0x7d0954ea},
    {Part::U33, "u33-l1", "L1", true, 0x8bbe4f0c},
    {Part::U34, "u34-l1", "L1", true, 0xb2e73603},
    {Part::U35, "u35-l1", "L1", true, 0x0aaef4fc},
    {Part::U36, "u36-l1", "L1", true, 0x0577bb60},
};

const KnownRom* find_rom_by_crc(uint32_t crc) {
    for (auto& r : kRoms) if (r.crc == crc) return &r;
    return nullptr;
}

const char* part_file(Part p) {
    static const char* n[] = {"u98.bin", "u10.bin", "u11.bin", "u12.bin", "u13.bin", "u33.bin", "u34.bin", "u35.bin", "u36.bin"};
    return n[(int)p];
}

std::string part_label(Part p) {
    if (p == Part::Program) return tr(S::PartProgram);
    std::string f = part_file(p);
    for (auto& ch : f) ch = (char)toupper((unsigned char)ch);
    return fmt(S::PartSound, f.substr(0, f.find('.')));
}

static const KnownDisk kDisks[] = {
    {"a37a2c5e52ea936a715210d237874dd573bb002f", "MAME kinst.chd"},
    {"c867000d5d5fccf5e40f7f2ff4376f9f9460252c", "placa real (con datos de operador)"},
};

const KnownDisk* find_disk_by_sha1(const std::string& hex) {
    static KnownDisk out;
    for (auto& d : kDisks)
        if (hex == d.sha1) {
            out = d;
            if (&d == &kDisks[1]) out.origin = tr(S::DiskRealBoard);   // texto para la persona, en su idioma
            return &out;
        }
    return nullptr;
}
