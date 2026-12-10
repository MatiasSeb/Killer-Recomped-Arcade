// fsutil.h — abrir archivos con rutas Unicode (tildes, ñ) también en Windows.
#pragma once
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

FILE* fopen_u(const std::filesystem::path& p, const char* mode);
std::filesystem::path path_from_utf8(const std::string& s);
std::string path_to_utf8(const std::filesystem::path& p);

// Carpeta del ejecutable.
std::filesystem::path exe_dir();
// Argumentos del programa en UTF-8 (en Windows argv viene en la página de códigos ANSI).
std::vector<std::string> utf8_args(int argc, char** argv);
