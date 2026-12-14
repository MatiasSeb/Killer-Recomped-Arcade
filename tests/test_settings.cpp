#include "test_main.h"
#include "config.h"
#include "settings.h"
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
static const fs::path kExample = fs::path(KI_SOURCE_DIR) / "config" / "game.example.ini";

static std::string slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static Settings loaded(const fs::path& p) { Ini ini; ini.load(p.string()); Settings s; s.load(ini); return s; }

TEST(dsw_defaults_match_old) {
    CHECK(loaded(kExample).dsw() == 0xFFFFF1FFu);
}

TEST(dsw_blood_white_off_finishers) {
    Settings s = loaded(kExample);
    s.game.blood_white = true; s.game.finishing = false;
    CHECK(s.dsw() == (0xFFFFF1FFu & ~0x20u & ~0x8u));
}

TEST(save_roundtrip_is_identical) {
    fs::path p = kt::temp_dir("set_rt") / "game.ini";
    fs::copy_file(kExample, p);
    CHECK(loaded(p).save(p.string()));
    CHECK(slurp(p) == slurp(kExample));
}

TEST(save_changes_only_volume) {
    fs::path p = kt::temp_dir("set_vol") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    s.volume = 150;
    CHECK(s.save(p.string()));
    std::istringstream a(slurp(kExample)), b(slurp(p));
    std::string la, lb; int diffs = 0; bool vol = false;
    while (std::getline(a, la) && std::getline(b, lb))
        if (la != lb) { ++diffs; vol = lb.find("volume") != std::string::npos && lb.find("150") != std::string::npos; }
    CHECK(diffs == 1 && vol);
    CHECK(loaded(p).volume == 150);
}

// Autoguardado con base: un cambio hecho a mano en el archivo mientras el juego corre no se pisa;
// solo se escribe lo que cambió en el juego respecto de lo que se cargó.
static void edit_line(const fs::path& p, const std::string& from, const std::string& to) {
    std::string t = slurp(p);
    size_t i = t.find(from);
    CHECK(i != std::string::npos);
    if (i != std::string::npos) t.replace(i, from.size(), to);
    std::ofstream(p, std::ios::binary) << t;
}

TEST(save_with_base_keeps_hand_edits) {
    fs::path p = kt::temp_dir("set_base") / "game.ini";
    fs::copy_file(kExample, p);
    Settings base = loaded(p);
    Settings s = base;
    s.volume = 150;                                   // cambio hecho en el juego
    edit_line(p, "scanlines     = 0", "scanlines     = 2");   // edición a mano mientras corre
    CHECK(s.save(p.string(), &base));
    Settings r = loaded(p);
    CHECK(r.volume == 150);
    CHECK(r.scanlines == 2);
}

TEST(save_with_base_unchanged_writes_nothing) {
    fs::path p = kt::temp_dir("set_base0") / "game.ini";
    fs::copy_file(kExample, p);
    Settings base = loaded(p);
    edit_line(p, "free_play       = 1", "free_play       = 0");
    std::string before = slurp(p);
    CHECK(base.save(p.string(), &base));
    CHECK(slurp(p) == before);
}

static SDL_Event key(SDL_Scancode sc) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = sc; return e; }

TEST(capture_escape_cancels) {
    Settings s = loaded(kExample);
    SDL_Scancode before = s.players[0].keys[0];
    CHECK(s.capture(key(SDL_SCANCODE_ESCAPE), 0, 0, {}) == Settings::Capture::Cancelled);
    CHECK(s.players[0].keys[0] == before);
}

TEST(capture_steals_duplicate_key) {
    Settings s = loaded(kExample);
    CHECK(s.players[0].keys[0] == SDL_SCANCODE_Q);
    SDL_Scancode p2 = s.players[1].keys[0];
    CHECK(s.capture(key(SDL_SCANCODE_Q), 0, 3, {}) == Settings::Capture::Done);
    CHECK(s.players[0].keys[3] == SDL_SCANCODE_Q);
    CHECK(s.players[0].keys[0] == SDL_SCANCODE_UNKNOWN);
    CHECK(s.players[1].keys[0] == p2);
}

TEST(capture_backspace_clears) {
    Settings s = loaded(kExample);
    CHECK(s.capture(key(SDL_SCANCODE_BACKSPACE), 0, 2, {}) == Settings::Capture::Done);
    CHECK(s.players[0].keys[2] == SDL_SCANCODE_UNKNOWN && s.players[0].pad[2].id == -1);
}

TEST(capture_delete_is_assignable) {        // Supr es tecla por defecto del jugador 2
    Settings s = loaded(kExample);
    CHECK(s.capture(key(SDL_SCANCODE_DELETE), 1, B_LQ, {}) == Settings::Capture::Done);
    CHECK(s.players[1].keys[B_LQ] == SDL_SCANCODE_DELETE);
}

TEST(capture_respects_device) {
    Settings s = loaded(kExample);
    s.players[0].device = InputDevice::Pad;
    CHECK(s.capture(key(SDL_SCANCODE_Z), 0, 0, {}) == Settings::Capture::Ignored);
    CHECK(s.capture(key(SDL_SCANCODE_ESCAPE), 0, 0, {}) == Settings::Capture::Cancelled);   // Esc siempre cancela
}

TEST(capture_ignores_mouse) {
    Settings s = loaded(kExample);
    SDL_Event e{}; e.type = SDL_EVENT_MOUSE_MOTION;
    CHECK(s.capture(e, 0, 2, {}) == Settings::Capture::Ignored);
}

TEST(ini_load_text_reads_template) {
    std::string text = slurp(kExample);
    Ini ini;
    CHECK(ini.load_text(text, "plantilla"));
    CHECK(ini.num("audio.volume", -1) == 100);
    CHECK(ini.path() == "plantilla");
}

TEST(settings_display_roundtrip) {
    fs::path p = kt::temp_dir("set_disp") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    CHECK(s.display == 0);
    s.display = 2;
    CHECK(s.save(p.string()));
    CHECK(loaded(p).display == 2);
}

static SDL_Event pad(SDL_EventType t, int button, double seconds) {
    SDL_Event e{}; e.type = t; e.gbutton.button = (Uint8)button; e.gbutton.which = 7;
    e.gbutton.timestamp = (Uint64)(seconds * 1e9);
    return e;
}

TEST(capture_pad_tap_binds) {
    Settings s = loaded(kExample);
    CHECK(s.capture(pad(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_GAMEPAD_BUTTON_EAST, 10.0), 0, 0, {}) == Settings::Capture::Ignored);
    CHECK(s.capture(pad(SDL_EVENT_GAMEPAD_BUTTON_UP, SDL_GAMEPAD_BUTTON_EAST, 10.2), 0, 0, {}) == Settings::Capture::Done);
    CHECK(!s.players[0].pad[0].is_axis && s.players[0].pad[0].id == SDL_GAMEPAD_BUTTON_EAST);
}

TEST(capture_pad_hold_cancels) {
    Settings s = loaded(kExample);
    PadBinding before = s.players[0].pad[0];
    CHECK(s.capture(pad(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_GAMEPAD_BUTTON_EAST, 10.0), 0, 0, {}) == Settings::Capture::Ignored);
    CHECK(s.capture(pad(SDL_EVENT_GAMEPAD_BUTTON_UP, SDL_GAMEPAD_BUTTON_EAST, 11.2), 0, 0, {}) == Settings::Capture::Cancelled);
    CHECK(s.players[0].pad[0].id == before.id && s.players[0].pad[0].is_axis == before.is_axis);
}

TEST(capture_pad_release_without_press_ignored) {
    Settings s = loaded(kExample);
    // la suelta del botón que abrió la captura (A) no asigna nada
    CHECK(s.capture(pad(SDL_EVENT_GAMEPAD_BUTTON_UP, SDL_GAMEPAD_BUTTON_SOUTH, 5.0), 0, 0, {}) == Settings::Capture::Ignored);
}

static Settings from_text(const std::string& t) { Ini ini; ini.load_text(t, "mem"); Settings s; s.load(ini); return s; }
static SDL_Scancode sc(const char* n) { return SDL_GetScancodeFromName(n); }

TEST(default_keys_p1_arrows_qwe_asd) {
    for (const Settings& s : {from_text(""), loaded(kExample)}) {      // la plantilla no los pisa
        const PlayerMap& p = s.players[0];
        CHECK(p.keys[B_UP] == sc("Up") && p.keys[B_DOWN] == sc("Down") && p.keys[B_LEFT] == sc("Left") && p.keys[B_RIGHT] == sc("Right"));
        CHECK(p.keys[B_HQ] == sc("Q") && p.keys[B_HM] == sc("W") && p.keys[B_HF] == sc("E"));
        CHECK(p.keys[B_LQ] == sc("A") && p.keys[B_LM] == sc("S") && p.keys[B_LF] == sc("D"));
    }
}

TEST(default_keys_p2_do_not_clash_with_p1) {
    Settings s = from_text("");
    for (int a = 0; a < B_COUNT; ++a)
        for (int b = 0; b < B_COUNT; ++b)
            CHECK(s.players[0].keys[a] != s.players[1].keys[b]);
}

TEST(device_defaults_and_roundtrip) {
    CHECK(from_text("").players[0].device == InputDevice::Both);
    CHECK(from_text("[input.p2]\ndevice = pad\n").players[1].device == InputDevice::Pad);
    CHECK(from_text("[input.p1]\ndevice = keyboard\n").players[0].device == InputDevice::Keyboard);
    fs::path p = kt::temp_dir("set_dev") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    s.players[0].device = InputDevice::Keyboard;
    s.players[1].device = InputDevice::Pad;
    CHECK(s.save(p.string()));
    Settings r = loaded(p);
    CHECK(r.players[0].device == InputDevice::Keyboard && r.players[1].device == InputDevice::Pad);
    CHECK(r.players[0].uses_keyboard() && !r.players[0].uses_pad());
    CHECK(!r.players[1].uses_keyboard() && r.players[1].uses_pad());
}

TEST(vsync_on_by_default) {
    CHECK(from_text("").vsync);
    CHECK(loaded(kExample).vsync);
    CHECK(!from_text("[video]\nvsync = 0\n").vsync);
}

TEST(language_roundtrip) {
    CHECK(from_text("").language == "auto");
    CHECK(from_text("[launcher]\nlanguage = EN\n").language == "en");
    CHECK(from_text("[launcher]\nlanguage = klingon\n").language == "auto");
    fs::path p = kt::temp_dir("set_lang") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    s.language = "es";
    CHECK(s.save(p.string()));
    CHECK(loaded(p).language == "es");
}

TEST(coinage_used_without_free_play) {
    Settings s = from_text("[game]\nfree_play = 0\ncoinage_bits = 0x2E00\n");
    CHECK((s.dsw() & 0x3E00u) == 0x2E00u);            // German-1
    s.game.free_play = true;
    CHECK((s.dsw() & 0x3E00u) == 0x3000u);            // USA-Free Play
}

TEST(coinage_roundtrip) {
    fs::path p = kt::temp_dir("set_coin") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    s.game.free_play = false;
    s.game.coinage_bits = 0x1C00;                     // French-2
    CHECK(s.save(p.string()));
    Settings r = loaded(p);
    CHECK(!r.game.free_play && r.game.coinage_bits == 0x1C00u);
}

TEST(coinage_table_names_every_option) {
    CHECK(kCoinageCount == 17);
    for (int i = 0; i < kCoinageCount; ++i) {
        CHECK(kCoinage[i].name && kCoinage[i].name[0]);
        CHECK((kCoinage[i].bits & ~0x3E00u) == 0);
        CHECK(kCoinage[i].bits != 0x3000u && kCoinage[i].bits != 0x2000u && kCoinage[i].bits != 0x1000u);   // gratis va aparte
    }
}

// [net] delay = auto | 0-8 y la última IP de la pestaña Online.
TEST(net_delay_auto_roundtrip) {
    fs::path p = kt::temp_dir("set_net") / "game.ini";
    fs::copy_file(kExample, p);
    Settings s = loaded(p);
    CHECK(s.net_delay == -1 && s.net_last_peer.empty());
    s.net_delay = 3; s.net_last_peer = "203.0.113.7:7845";
    CHECK(s.save(p.string()));
    Settings r = loaded(p);
    CHECK(r.net_delay == 3 && r.net_last_peer == "203.0.113.7:7845");
    r.net_delay = -1;
    CHECK(r.save(p.string()));
    CHECK(loaded(p).net_delay == -1);
    CHECK(slurp(p).find("delay         = auto") != std::string::npos);
}
