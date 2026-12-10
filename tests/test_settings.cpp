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

static SDL_Event key(SDL_Scancode sc) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = sc; return e; }

TEST(capture_escape_cancels) {
    Settings s = loaded(kExample);
    SDL_Scancode before = s.players[0].keys[0];
    CHECK(s.capture(key(SDL_SCANCODE_ESCAPE), 0, 0, {}) == Settings::Capture::Cancelled);
    CHECK(s.players[0].keys[0] == before);
}

TEST(capture_steals_duplicate_key) {
    Settings s = loaded(kExample);
    CHECK(s.players[0].keys[0] == SDL_SCANCODE_U);
    SDL_Scancode p2 = s.players[1].keys[0];
    CHECK(s.capture(key(SDL_SCANCODE_U), 0, 3, {}) == Settings::Capture::Done);
    CHECK(s.players[0].keys[3] == SDL_SCANCODE_U);
    CHECK(s.players[0].keys[0] == SDL_SCANCODE_UNKNOWN);
    CHECK(s.players[1].keys[0] == p2);
}

TEST(capture_delete_clears) {
    Settings s = loaded(kExample);
    CHECK(s.capture(key(SDL_SCANCODE_DELETE), 0, 2, {}) == Settings::Capture::Done);
    CHECK(s.players[0].keys[2] == SDL_SCANCODE_UNKNOWN && s.players[0].pad[2].id == -1);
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
