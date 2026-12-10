// scan.h — reconoce lo que entrega la persona (carpetas, zips, CHD, .img) por contenido.
#pragma once
#include <atomic>
#include "known.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

enum class DiskFormat { Raw, Ultra64Img, Chd };

struct Found {
    std::string where;                 // para mostrar: "kinst.zip › ki-l15d.u98" o la ruta
    std::filesystem::path container;   // archivo en disco (el zip, o el propio archivo)
    std::string entry;                 // nombre dentro del zip; vacío si es archivo suelto
};
struct RomHit { const KnownRom* rom; Found from; };
struct DiskHit {
    DiskFormat format;
    Found from;
    uint64_t data_offset = 0;          // bytes antes del primer sector (13 en el .img de Ultra64)
    std::string raw_sha1;              // del CHD; vacío para .img/crudo hasta instalar
    const KnownDisk* known = nullptr;
};
struct ScanIssue { std::string where; std::string message; };

struct ScanResult {
    std::optional<RomHit> program;    // la versión que se usará (la probada si hay varias)
    std::vector<RomHit> programs;      // todas las versiones del programa encontradas (sin repetir)
    std::map<Part, RomHit> sound;
    std::optional<DiskHit> disk;
    std::vector<std::string> unknown_512k;
    std::vector<ScanIssue> issues;
    bool complete() const { return program && sound.size() == (size_t)kSoundParts && disk; }
    std::vector<Part> missing() const;  // solo ROMs (el disco se mira en `disk`)
};

// cancel: si se pone a true, el examen se detiene en el próximo archivo (resultado parcial).
ScanResult scan(const std::vector<std::filesystem::path>& inputs, const std::atomic<bool>* cancel = nullptr);
