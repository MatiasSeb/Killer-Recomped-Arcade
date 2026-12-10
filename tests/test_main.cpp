// test_main.cpp — ejecuta todas las pruebas registradas con TEST().
#include "test_main.h"
#include <cstring>

namespace kt {
std::vector<Case>& registry() { static std::vector<Case> r; return r; }
static int g_fails_in_case = 0;
void fail(const char* file, int line, const char* expr) {
    fprintf(stderr, "    FALLA %s:%d: %s\n", file, line, expr);
    ++g_fails_in_case;
}
std::filesystem::path env_dir(const char* var) {
    const char* v = getenv(var);
    if (!v || !*v) throw Skip{std::string(var) + " no definida"};
    std::filesystem::path p = std::filesystem::path((const char8_t*)v);
    if (!std::filesystem::exists(p)) throw Skip{std::string(var) + " no existe"};
    return p;
}
static std::filesystem::path g_root;
std::filesystem::path temp_dir(const std::string& name) {
    if (g_root.empty()) {
        g_root = std::filesystem::temp_directory_path() / ("ki_tests_" + std::to_string(rand()) + std::to_string(time(nullptr)));
    }
    auto p = g_root / std::filesystem::path((const char8_t*)name.c_str());
    std::filesystem::remove_all(p);
    std::filesystem::create_directories(p);
    return p;
}
}  // namespace kt

int main(int argc, char** argv) {
    int ok = 0, skipped = 0, failed = 0;
    for (auto& c : kt::registry()) {
        if (argc > 1 && !strstr(c.name, argv[1])) continue;
        kt::g_fails_in_case = 0;
        try {
            c.fn();
            if (kt::g_fails_in_case) { printf("FALLA  %s\n", c.name); ++failed; }
            else { printf("ok     %s\n", c.name); ++ok; }
        } catch (kt::Skip& s) {
            printf("saltada %s (%s)\n", c.name, s.why.c_str()); ++skipped;
        } catch (std::exception& e) {
            printf("FALLA  %s (excepción: %s)\n", c.name, e.what()); ++failed;
        }
    }
    std::error_code ec;
    if (!kt::g_root.empty()) std::filesystem::remove_all(kt::g_root, ec);
    printf("%d ok, %d saltadas, %d fallidas\n", ok, skipped, failed);
    return failed ? 1 : 0;
}
