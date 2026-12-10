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

TEST(strings_complete_english) {
    set_language(Lang::En);
    for (int i = 0; i < (int)S::Count; ++i) {
        const char* t = tr((S)i);
        CHECK(t != nullptr && t[0] != 0);
    }
    CHECK(std::string(tr(S::Fullscreen)) == "Fullscreen");
    set_language(Lang::Es);
    CHECK(std::string(tr(S::Fullscreen)) == "Pantalla completa");
}

TEST(strings_english_differs_where_it_should) {
    // Un texto en inglés idéntico al español casi siempre es un olvido (salvo nombres propios).
    int same = 0;
    for (int i = 0; i < (int)S::Count; ++i) {
        set_language(Lang::Es); std::string es = tr((S)i);
        set_language(Lang::En); std::string en = tr((S)i);
        if (es == en) ++same;
    }
    set_language(Lang::Es);
    CHECK(same <= 12);          // AppTitle, Scanlines, Start, Monitor, Error, Language, "no", ...
}

TEST(strings_fmt) {
    set_language(Lang::Es);
    CHECK(fmt(S::Slot, 3) == "Ranura 3");
    CHECK(fmt(S::ErrOpen, std::string("a.zip")) == "no se pudo abrir a.zip");
    set_language(Lang::En);
    CHECK(fmt(S::SlotSaved, 10) == "Saved to slot 10");
    set_language(Lang::Es);
}

TEST(language_choice) {
    CHECK(lang_from_locales({"es"}) == Lang::Es);
    CHECK(lang_from_locales({"fr", "en"}) == Lang::En);
    CHECK(lang_from_locales({"pt", "es"}) == Lang::Es);
    CHECK(lang_from_locales({"de"}) == Lang::En);
    CHECK(lang_from_locales({}) == Lang::En);
    CHECK(parse_language("auto", Lang::Es) == Lang::Es);
    CHECK(parse_language("en", Lang::Es) == Lang::En);
    CHECK(parse_language("es", Lang::En) == Lang::Es);
}
