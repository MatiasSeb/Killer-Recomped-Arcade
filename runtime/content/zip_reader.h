// zip_reader.h — lectura de .zip (sets de MAME) sobre miniz. Rutas Unicode en Windows.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct ZipEntry { std::string name; uint64_t size; uint32_t crc; };

class ZipReader {
public:
    ZipReader();
    ~ZipReader();
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;
    bool open(const std::filesystem::path& path, std::string* err);
    const std::vector<ZipEntry>& entries() const { return entries_; }
    bool extract(size_t index, std::vector<uint8_t>& out, std::string* err) const;
    bool extract_to_file(size_t index, const std::filesystem::path& dst, std::string* err) const;
    // Primeros n bytes de una entrada sin descomprimirla entera (para mirar cabeceras).
    bool read_prefix(size_t index, size_t n, std::vector<uint8_t>& out, std::string* err) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<ZipEntry> entries_;
    std::string name_;
};
