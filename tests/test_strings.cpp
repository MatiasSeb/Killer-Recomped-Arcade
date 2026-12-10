#include "test_main.h"
#include "ui/strings.h"
#include "embedded.h"
#include <fstream>
#include <sstream>
#include <string>

TEST(strings_complete) {
    for (int i = 0; i < (int)S::Count; ++i) {
        const char* t = tr((S)i);
        CHECK(t != nullptr && t[0] != 0);
    }
    CHECK(std::string(tr(S::Fullscreen)) == "Pantalla completa");
}

TEST(embedded_ini_matches_template) {
    std::ifstream f(std::string(KI_SOURCE_DIR) + "/config/game.example.ini", std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    std::string want = ss.str();
    CHECK(kGameExampleIniSize == want.size());
    CHECK(std::string((const char*)kGameExampleIni, kGameExampleIniSize) == want);
}
