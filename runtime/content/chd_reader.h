// chd_reader.h — discos .chd de MAME (v5: zlib, lzma, huffman, flac) sobre libchdr.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct ChdInfo { uint32_t version = 0; uint64_t logical_bytes = 0; uint32_t hunk_bytes = 0; std::string raw_sha1; };

// Solo la cabecera.
bool chd_probe(const std::filesystem::path& path, ChdInfo* out, std::string* err);
// Cabecera desde memoria (los primeros 128 bytes bastan), p. ej. de un CHD dentro de un zip.
bool chd_probe_memory(const uint8_t* head, size_t n, uint64_t file_size, ChdInfo* out, std::string* err);
// Descomprime todo y comprueba que el SHA1 del resultado sea el que guarda el CHD.
bool chd_extract(const std::filesystem::path& chd, std::vector<uint8_t>& out, std::string* err,
                 std::function<void(double)> progress = {});
