// disk.h — imagen del disco duro de KI.
//
// Formatos soportados:
//   * .img del emulador Ultra64: cabecera de texto "AG <cil> <cabezas> <sectores>\n" (13 bytes en
//     el volcado del usuario) seguida de los sectores crudos. El sector 0 es la etiqueta de texto
//     "Killer Instinct v1.0 ... (c) Copyright Rare Ltd 1994".
//   * .raw / .bin crudo (por ejemplo `chdman extracthd -i kinst.chd -o kinst.raw`).
// La imagen del usuario NUNCA se modifica: las escrituras del juego (auditorías, ajustes)
// van a un archivo overlay aparte (saves/ki1_disk.ovl).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct DiskGeometry { uint32_t cyls = 0, heads = 0, spt = 0; };

class Disk {
public:
    bool open(const std::string& path, const std::string& overlay_path, std::string* err);
    uint32_t sectors() const { return sector_count_; }
    const DiskGeometry& geometry() const { return geo_; }
    uint64_t data_offset() const { return data_offset_; }
    bool read(uint32_t lba, uint8_t* out512) const;
    bool write(uint32_t lba, const uint8_t* in512);
    bool flush_overlay();
    const std::string& label() const { return label_; }
    const std::vector<uint8_t>& raw() const { return data_; }
    using Overlay = std::map<uint32_t, std::vector<uint8_t>>;
    const Overlay& overlay() const { return overlay_; }
    uint64_t overlay_gen() const { return overlay_gen_; }
    void set_overlay(const Overlay& o, uint64_t gen) { if (gen != overlay_gen_) { overlay_ = o; overlay_gen_ = gen; overlay_dirty_ = true; } }

    // Analiza la cabecera sin cargar la imagen (lo usa ki_tool).
    static bool probe(const std::string& path, uint64_t* data_off, DiskGeometry* geo, uint64_t* file_size, std::string* err);

private:
    std::vector<uint8_t> data_;
    std::map<uint32_t, std::vector<uint8_t>> overlay_;
    std::string overlay_path_;
    bool overlay_dirty_ = false;
    uint64_t overlay_gen_ = 0;             // sube en cada escritura (para las instantáneas del rollback)
    uint32_t sector_count_ = 0;
    uint64_t data_offset_ = 0;
    DiskGeometry geo_;
    std::string label_;
};
