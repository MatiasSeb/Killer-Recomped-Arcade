#include "ui/strings.h"
#include <atomic>
#include <cstdio>

static const char* const kEs[] = {
#define KI_UI_ES(id, es, en) es,
    KI_UI_STRINGS(KI_UI_ES)
#undef KI_UI_ES
};
static const char* const kEn[] = {
#define KI_UI_EN(id, es, en) en,
    KI_UI_STRINGS(KI_UI_EN)
#undef KI_UI_EN
};
static_assert(sizeof kEs / sizeof kEs[0] == (int)S::Count, "tabla de textos incompleta");
static_assert(sizeof kEn / sizeof kEn[0] == (int)S::Count, "tabla de textos incompleta");

static std::atomic<Lang> g_lang{Lang::Es};   // el hilo de importación también traduce

void set_language(Lang l) { g_lang = l; }
Lang language() { return g_lang; }

const char* tr(S id) {
    int i = (int)id;
    if (i < 0 || i >= (int)S::Count) return "";
    return g_lang == Lang::En ? kEn[i] : kEs[i];
}

std::string fmt(S id, const std::string& arg) {
    std::string t = tr(id);
    size_t p = t.find("%s");
    return p == std::string::npos ? t + " " + arg : t.replace(p, 2, arg);
}

std::string fmt(S id, int arg) {
    std::string t = tr(id);
    size_t p = t.find("%d");
    return p == std::string::npos ? t + " " + std::to_string(arg) : t.replace(p, 2, std::to_string(arg));
}

Lang lang_from_locales(const std::vector<std::string>& langs) {
    for (auto& l : langs) {
        std::string s = l.substr(0, 2);
        if (s == "es") return Lang::Es;
        if (s == "en") return Lang::En;
    }
    return Lang::En;
}

Lang parse_language(const std::string& v, Lang system) {
    if (v == "es") return Lang::Es;
    if (v == "en") return Lang::En;
    return system;
}
