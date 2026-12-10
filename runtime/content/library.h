// library.h — la carpeta de datos: copias verificadas de los volcados + library.json.
//
//   <datos>/roms/u98.bin, u10.bin ... u36.bin
//   <datos>/disk/ki.raw    sectores crudos
//   <datos>/disk/ki.ovl    lo que escribe el juego (el ki.raw nunca se toca)
//   <datos>/config/  <datos>/saves/  <datos>/library.json
#pragma once
#include "scan.h"
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Una versión del programa (U98) guardada en <datos>/roms/programs/<crc>.bin.
struct ProgramInfo { std::string revision; bool tested = false; std::string crc; };

struct Library {
    std::filesystem::path root;
    std::string program_revision;      // "L1.5d"; vacío si falta
    bool program_tested = false;
    std::string program_crc;           // "7b65ca3d"
    std::vector<ProgramInfo> programs; // versiones disponibles (la activa incluida); se elige con select_program
    std::map<std::string, std::string> sound_crc;   // "u10" -> "b6cc155f"
    std::string disk_origin;           // "MAME kinst.chd", "placa real ...", "desconocido (no verificado)"
    std::string disk_sha1;             // vacío si falta
    uint64_t content_version = 1;

    bool complete() const { return !program_crc.empty() && sound_crc.size() == (size_t)kSoundParts && !disk_sha1.empty(); }
    std::filesystem::path rom() const { return root / "roms" / "u98.bin"; }
    std::vector<std::filesystem::path> sound() const;   // solo las que hay, en orden U10..U36
    std::filesystem::path disk() const { return root / "disk" / "ki.raw"; }
    std::filesystem::path overlay() const { return root / "disk" / "ki.ovl"; }
    std::filesystem::path saves() const { return root / "saves"; }
};

// exe_dir/data si existe exe_dir/portable.txt; si no, %LOCALAPPDATA%\KI1Recomp.
std::filesystem::path default_data_dir(const std::filesystem::path& exe_dir);

// Copia a data_dir lo que encontró el escaneo (conservando lo ya instalado que no venga ahora).
bool install(const ScanResult& scan, const std::filesystem::path& data_dir, Library* out, std::string* err,
             std::function<void(const char* step, double)> progress = {});
bool load_library(const std::filesystem::path& data_dir, Library* out, std::string* err);
// Cambia la versión del programa que se juega (copia programs/<crc>.bin a roms/u98.bin).
bool select_program(const std::filesystem::path& data_dir, const std::string& crc, Library* out, std::string* err);
// Para mostrar: el origen del disco en el idioma actual.
std::string disk_origin_text(const Library& l);
