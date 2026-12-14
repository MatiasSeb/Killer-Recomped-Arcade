// settings.cpp — ajustes del jugador y su game.ini (antes vivían en Host, main.cpp).
#include "settings.h"
#include <algorithm>
#include <utility>

const char* const kButtonKeys[B_COUNT] = {
    "high_quick", "high_medium", "high_fierce", "low_quick", "low_medium", "low_fierce",
    "up", "down", "left", "right", "start", "coin"};
const uint32_t kButtonBits[B_COUNT] = {
    0x001, 0x002, 0x004, 0x008, 0x010, 0x020, 0x040, 0x080, 0x100, 0x200, 0x400, 0x800};
// Jugador 1: flechas para moverse, Q W E puños (rápido, medio, fuerte), A S D patadas.
const char* const kDefaultKeysP1[B_COUNT] = {"Q", "W", "E", "A", "S", "D", "Up", "Down", "Left", "Right", "1", "5"};
// Jugador 2 (mismo teclado, a la derecha): Insert/Home/PageUp puños, Delete/End/PageDown patadas
// (la misma forma 3x2 que QWE/ASD) y el teclado numérico 8 5 4 6 para moverse.
const char* const kDefaultKeysP2[B_COUNT] = {"Insert", "Home", "PageUp", "Delete", "End", "PageDown",
                                             "Keypad 8", "Keypad 5", "Keypad 4", "Keypad 6", "2", "6"};
// Mando moderno: puños arriba (X, Y, RB), patadas abajo (A, B, RT). "+eje" = gatillo/eje.
const char* const kDefaultPad[B_COUNT] = {"x", "y", "rightshoulder", "a", "b", "+righttrigger",
                                          "dpup", "dpdown", "dpleft", "dpright", "start", "back"};

const CoinageOption kCoinage[] = {
    {0x3E00, "USA-1"}, {0x3C00, "USA-2"}, {0x3A00, "USA-3"}, {0x3800, "USA-4"}, {0x3400, "USA-9"},
    {0x3200, "USA-10"}, {0x3600, "USA-ECA"},
    {0x2E00, "German-1"}, {0x2C00, "German-2"}, {0x2A00, "German-3"}, {0x2800, "German-4"}, {0x2600, "German-ECA"},
    {0x1E00, "French-1"}, {0x1C00, "French-2"}, {0x1A00, "French-3"}, {0x1800, "French-4"}, {0x1600, "French-ECA"},
};
const int kCoinageCount = (int)(sizeof kCoinage / sizeof kCoinage[0]);

static PadBinding parse_pad(const std::string& s) {
    PadBinding b;
    if (!s.empty() && s[0] == '+') { b.is_axis = true; b.id = SDL_GetGamepadAxisFromString(s.c_str() + 1); }
    else if (!s.empty()) b.id = SDL_GetGamepadButtonFromString(s.c_str());
    return b;
}

static const char* key_section(int p) { return p == 0 ? "input.p1." : "input.p2."; }
static const char* pad_section(int p) { return p == 0 ? "pad.p1." : "pad.p2."; }
static const char* default_key(int p, int b) { return p == 0 ? kDefaultKeysP1[b] : kDefaultKeysP2[b]; }
static const char* const kDeviceNames[] = {"both", "keyboard", "pad"};
static InputDevice parse_device(const std::string& s) {
    std::string v = Ini::lower(s);
    if (v == "keyboard") return InputDevice::Keyboard;
    if (v == "pad") return InputDevice::Pad;
    return InputDevice::Both;
}

void Settings::load(const Ini& ini) {
    volume = std::clamp(ini.num("audio.volume", 100), 0, 400);
    sound_filter = ini.flag("audio.filter", false);
    fullscreen = ini.flag("video.fullscreen", false);
    filter_linear = Ini::lower(ini.str("video.filter", "nearest")) == "linear";
    integer_scale = ini.flag("video.integer_scale", true);
    vsync = ini.flag("video.vsync", true);
    pace = ini.flag("video.pace", true);
    scanlines = std::clamp(ini.num("video.scanlines", 0), 0, 2);
    crt = std::clamp(ini.num("video.crt", 0), 0, 2);
    scale = std::clamp(ini.num("video.scale", 3), 1, 8);
    display = std::max(0, ini.num("video.display", 0));
    deadzone = ini.num("pad.deadzone", 12000);
    check_updates = ini.flag("launcher.check_updates", true);
    language = Ini::lower(ini.str("launcher.language", "auto"));
    if (language != "es" && language != "en") language = "auto";
    {
        std::string d = Ini::lower(ini.str("net.delay", "auto"));
        net_delay = d == "auto" ? -1 : std::clamp(atoi(d.c_str()), 0, 8);
    }
    net_last_peer = ini.str("net.last_peer", "");

    game.blood_level = std::clamp(ini.num("game.blood_level", 3), 0, 3);
    game.blood_white = Ini::lower(ini.str("game.blood_color", "red")) == "white";
    game.finishing = ini.flag("game.finishing_moves", true);
    game.demo_sounds = ini.flag("game.demo_sounds", true);
    game.warning = ini.flag("game.display_warning", true);
    game.free_play = ini.flag("game.free_play", true);
    game.coinage_bits = (uint32_t)ini.num("game.coinage_bits", 0x3E00) & 0x3E00u;

    for (int p = 0; p < 2; ++p) {
        for (int b = 0; b < B_COUNT; ++b) {
            std::string k = ini.str(std::string(key_section(p)) + kButtonKeys[b], default_key(p, b));
            SDL_Scancode sc = SDL_GetScancodeFromName(k.c_str());
            if (sc == SDL_SCANCODE_UNKNOWN && !k.empty()) SDL_Log("[input] tecla desconocida '%s'", k.c_str());
            players[p].keys[b] = sc;
            players[p].pad[b] = parse_pad(ini.str(std::string(pad_section(p)) + kButtonKeys[b], kDefaultPad[b]));
        }
        players[p].pad_index = ini.num(p == 0 ? "pad.p1_index" : "pad.p2_index", p);
        players[p].device = parse_device(ini.str(std::string(key_section(p)) + "device", "both"));
    }
}

uint32_t Settings::dsw() const {
    uint32_t dsw = 0xFFFFFFFFu;
    dsw = (dsw & ~0x3u) | (uint32_t)(game.blood_level & 3);
    if (!game.demo_sounds) dsw &= ~0x4u;
    if (!game.finishing) dsw &= ~0x8u;
    if (!game.warning) dsw &= ~0x10u;
    if (game.blood_white) dsw &= ~0x20u;
    if (game.free_play) dsw = (dsw & ~0x3E00u) | 0x3000u;      // USA-Free Play
    else dsw = (dsw & ~0x3E00u) | (game.coinage_bits & 0x3E00u);
    return dsw;
}

SDL_DisplayID Settings::display_id() const {
    int n = 0;
    SDL_DisplayID id = 0;
    if (SDL_DisplayID* ids = SDL_GetDisplays(&n)) {
        if (display >= 0 && display < n) id = ids[display];
        SDL_free(ids);
    }
    return id ? id : SDL_GetPrimaryDisplay();
}

void Settings::apply_language() const {
    std::vector<std::string> langs;
    int n = 0;
    if (SDL_Locale** loc = SDL_GetPreferredLocales(&n)) {
        for (int i = 0; i < n; ++i) if (loc[i] && loc[i]->language) langs.push_back(loc[i]->language);
        SDL_free(loc);
    }
    const char* force = getenv("KI_LANG");          // pruebas: forzar el idioma (es / en)
    set_language(parse_language(force ? force : language, lang_from_locales(langs)));
}

std::string Settings::key_label(int p, int b) const {
    SDL_Scancode sc = players[p].keys[b];
    return sc == SDL_SCANCODE_UNKNOWN ? "-" : SDL_GetScancodeName(sc);
}

std::string Settings::pad_label(int p, int b) const {
    const PadBinding& pb = players[p].pad[b];
    if (pb.id < 0) return "-";
    const char* s = pb.is_axis ? SDL_GetGamepadStringForAxis((SDL_GamepadAxis)pb.id)
                               : SDL_GetGamepadStringForButton((SDL_GamepadButton)pb.id);
    return std::string(pb.is_axis ? "+" : "") + (s ? s : "?");
}

bool Settings::save(const std::string& ini_path, const Settings* base) const {
    // Solo se escriben las claves cuyo valor cambia respecto de lo que el archivo ya dice (o de su
    // valor por defecto si falta): guardar sin cambios deja el archivo idéntico.
    Ini cur;
    cur.load(ini_path);
    auto kv = diff(cur);
    if (base && !kv.empty()) {
        // la base como .ini (solo sus valores no por defecto; el resto cae en el defecto)
        Ini empty, bi;
        for (auto& [k, v] : base->diff(empty)) bi.set(k, v);
        auto changed = diff(bi);                      // lo que cambió en el juego
        std::vector<std::pair<std::string, std::string>> keep;
        for (auto& e : kv)
            for (auto& c : changed)
                if (c.first == e.first) { keep.push_back(e); break; }
        kv.swap(keep);
    }
    if (kv.empty()) return true;
    return Ini::update_file(ini_path, kv);
}

std::vector<std::pair<std::string, std::string>> Settings::diff(const Ini& cur) const {
    std::vector<std::pair<std::string, std::string>> kv;
    auto put = [&](const std::string& k, const std::string& v, const std::string& def) {
        if (cur.str(k, def) != v) kv.push_back({k, v});
    };
    auto put_flag = [&](const std::string& k, bool v, bool def) {
        if (cur.flag(k, def) != v) kv.push_back({k, v ? "1" : "0"});
    };
    auto put_num = [&](const std::string& k, int v, int def) {
        if (cur.num(k, def) != v) kv.push_back({k, std::to_string(v)});
    };
    put_num("audio.volume", volume, 100);
    put_flag("audio.filter", sound_filter, false);
    put_flag("video.fullscreen", fullscreen, false);
    if ((Ini::lower(cur.str("video.filter", "nearest")) == "linear") != filter_linear)
        kv.push_back({"video.filter", filter_linear ? "linear" : "nearest"});
    put_flag("video.integer_scale", integer_scale, true);
    put_flag("video.vsync", vsync, true);
    put_num("video.scanlines", scanlines, 0);
    put_num("video.crt", crt, 0);
    put_num("video.display", display, 0);
    put_flag("launcher.check_updates", check_updates, true);
    put("launcher.language", language, "auto");
    {
        std::string d = Ini::lower(cur.str("net.delay", "auto"));
        int now = d == "auto" ? -1 : std::clamp(atoi(d.c_str()), 0, 8);
        if (now != net_delay) kv.push_back({"net.delay", net_delay < 0 ? "auto" : std::to_string(net_delay)});
    }
    put("net.last_peer", net_last_peer, "");
    put_num("game.blood_level", game.blood_level, 3);
    if ((Ini::lower(cur.str("game.blood_color", "red")) == "white") != game.blood_white)
        kv.push_back({"game.blood_color", game.blood_white ? "white" : "red"});
    put_flag("game.finishing_moves", game.finishing, true);
    put_flag("game.demo_sounds", game.demo_sounds, true);
    put_flag("game.display_warning", game.warning, true);
    put_flag("game.free_play", game.free_play, true);
    if (((uint32_t)cur.num("game.coinage_bits", 0x3E00) & 0x3E00u) != game.coinage_bits) {
        char hx[16]; snprintf(hx, sizeof hx, "0x%04X", game.coinage_bits);
        kv.push_back({"game.coinage_bits", hx});
    }
    put_num("pad.p1_index", players[0].pad_index, 0);
    put_num("pad.p2_index", players[1].pad_index, 1);
    for (int p = 0; p < 2; ++p) {
        std::string dk = std::string(key_section(p)) + "device";
        if (parse_device(cur.str(dk, "both")) != players[p].device)
            kv.push_back({dk, kDeviceNames[(int)players[p].device]});
    }
    for (int p = 0; p < 2; ++p)
        for (int b = 0; b < B_COUNT; ++b) {
            std::string ks = key_label(p, b), ps = pad_label(p, b);
            std::string kk = std::string(key_section(p)) + kButtonKeys[b], pk = std::string(pad_section(p)) + kButtonKeys[b];
            // comparar por significado (la tecla), no por texto: "w" y "W" son la misma
            if (SDL_GetScancodeFromName(cur.str(kk, default_key(p, b)).c_str()) != players[p].keys[b])
                kv.push_back({kk, ks == "-" ? "" : ks});
            PadBinding was = parse_pad(cur.str(pk, kDefaultPad[b]));
            if (was.is_axis != players[p].pad[b].is_axis || was.id != players[p].pad[b].id)
                kv.push_back({pk, ps == "-" ? "" : ps});
        }
    return kv;
}

void Settings::reset_bindings(int p) {
    for (int b = 0; b < B_COUNT; ++b) {
        players[p].keys[b] = SDL_GetScancodeFromName(default_key(p, b));
        players[p].pad[b] = parse_pad(kDefaultPad[b]);
    }
}

Settings::Capture Settings::capture(const SDL_Event& e, int p, int b, const std::vector<SDL_Gamepad*>& pads) {
    PlayerMap& pl = players[p];
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat) return Capture::Ignored;
        cap_button_ = -1;                                // una tecla cierra la captura: nada pendiente del mando
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) return Capture::Cancelled;
        if (e.key.scancode == SDL_SCANCODE_BACKSPACE) {     // Retroceso deja libre (Supr se puede asignar)
            pl.keys[b] = SDL_SCANCODE_UNKNOWN;
            pl.pad[b] = PadBinding{};
            return Capture::Done;
        }
        if (!pl.uses_keyboard()) return Capture::Ignored;
        for (int o = 0; o < B_COUNT; ++o)                // una tecla, un botón (dentro del mismo jugador)
            if (o != b && pl.keys[o] == e.key.scancode) pl.keys[o] = SDL_SCANCODE_UNKNOWN;
        pl.keys[b] = e.key.scancode;
        return Capture::Done;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE || !pl.uses_pad()) return Capture::Ignored;
        cap_button_ = e.gbutton.button; cap_which_ = e.gbutton.which; cap_t0_ = e.gbutton.timestamp;
        return Capture::Ignored;                         // se decide al soltar: toque asigna, mantener cancela
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (cap_button_ != e.gbutton.button || cap_which_ != e.gbutton.which) return Capture::Ignored;
        cap_button_ = -1;
        if (e.gbutton.timestamp - cap_t0_ >= kHoldCancelNs) return Capture::Cancelled;
        for (int o = 0; o < B_COUNT; ++o)
            if (o != b && !pl.pad[o].is_axis && pl.pad[o].id == e.gbutton.button) pl.pad[o] = PadBinding{};
        pl.pad[b] = PadBinding{false, e.gbutton.button};
        for (size_t i = 0; i < pads.size(); ++i)         // el mando que se usó pasa a ser el de este jugador
            if (SDL_GetGamepadID(pads[i]) == e.gbutton.which) { pl.pad_index = (int)i; break; }
        return Capture::Done;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if ((e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && e.gaxis.axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) || e.gaxis.value < 16000)
            return Capture::Ignored;
        if (!pl.uses_pad()) return Capture::Ignored;
        for (int o = 0; o < B_COUNT; ++o)
            if (o != b && pl.pad[o].is_axis && pl.pad[o].id == e.gaxis.axis) pl.pad[o] = PadBinding{};
        pl.pad[b] = PadBinding{true, e.gaxis.axis};
        for (size_t i = 0; i < pads.size(); ++i)
            if (SDL_GetGamepadID(pads[i]) == e.gaxis.which) { pl.pad_index = (int)i; break; }
        return Capture::Done;
    default:
        return Capture::Ignored;
    }
}
