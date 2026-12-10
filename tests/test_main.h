// test_main.h — mini-runner de pruebas sin dependencias (ki_tests).
#pragma once
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kt {
struct Skip { std::string why; };
struct Case { const char* name; void (*fn)(); };
std::vector<Case>& registry();
struct Reg { Reg(const char* n, void (*f)()) { registry().push_back({n, f}); } };
void fail(const char* file, int line, const char* expr);
// Ruta de una variable de entorno de prueba (KI_TEST_CD / KI_TEST_DUMPS); salta la prueba si falta.
std::filesystem::path env_dir(const char* var);
// Carpeta temporal nueva y vacía para una prueba (se borra al terminar el programa).
std::filesystem::path temp_dir(const std::string& name);
}  // namespace kt

#define TEST(name) static void name(); static kt::Reg reg_##name(#name, name); static void name()
#define CHECK(expr) do { if (!(expr)) kt::fail(__FILE__, __LINE__, #expr); } while (0)
#define SKIP(why) throw kt::Skip{why}
