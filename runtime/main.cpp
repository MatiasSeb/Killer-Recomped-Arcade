// main.cpp — host SDL3 del recomp de Killer Instinct: ventana, entrada (teclado + mandos, 2
// jugadores), sincronización a 58.98 Hz, hotkeys, savestates y modo captura.
#include "config.h"
#include "machine.h"
#include "netplay.h"
#include "settings.h"
#include "crt.h"
#include "audio_filter.h"
#include "ui/imgui_layer.h"
#include "ui/launcher.h"
#include "embedded.h"
#include <memory>
#include "ui/panels.h"
#include "ui/strings.h"
#include "ui/theme.h"
#include "imgui.h"
#include "content/library.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#ifndef KI1_ROOM_SERVER
#define KI1_ROOM_SERVER ""
#endif

namespace fs = std::filesystem;

void ki_enable_call_capture();
void ki_opstats_dump();
extern bool g_opstats_on;
static long long g_ops_from = -1, g_ops_to = -1;   // KI_OPSTATS=desde:hasta (frames)

struct Options {
    bool from_launcher = false;     // la partida la abrió el launcher (F10 ofrece volver a él)
    std::string ini = "game.ini";
    std::string data_dir;                       // --data: carpeta de datos (ki_tool import)
    bool interp_only = false;
    bool capture = false;
    bool headless = false;
    long long max_frames = -1;
    long long shot_frame = -1;
    std::string shot_path = "screenshot.bmp";
    std::string load_state;
    std::string record, replay, input_script;   // entradas: grabar / reproducir (binario) / guion de texto
    std::string wav;                            // volcar el audio de la DCS a un WAV
    long long save_frame = -1;                  // --save-at: guardar un savestate en ese frame
    std::string save_path;
    // online: 0 = no, 1 = anfitrión, 2 = invitado, 3 = prueba local de rollback.
    // Con net.room, 1 crea una sala y 2 se une a net.room_code (sin IP).
    int net_mode = 0;
    NetConfig net;
};

// --delay sin dar: se toma de game.ini ([net] delay = auto | 0-8). -1 en NetConfig es "automático".
constexpr int kDelayFromIni = -99;

// ------------------------------------------------------------------ WAV mono 16 bits
struct WavWriter {
    FILE* f = nullptr;
    uint32_t samples = 0, rate = 0;
    bool open(const std::string& path, uint32_t r) {
        f = fopen_u(path_from_utf8(path), "wb");
        rate = r;
        if (f) { uint8_t z[44] = {}; fwrite(z, 1, 44, f); }
        return f != nullptr;
    }
    void write(const int16_t* s, size_t n) { if (f) { fwrite(s, 2, n, f); samples += (uint32_t)n; } }
    void close() {
        if (!f) return;
        auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
        auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
        fseek(f, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, f); u32(36 + samples * 2); fwrite("WAVEfmt ", 1, 8, f);
        u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
        fwrite("data", 1, 4, f); u32(samples * 2);
        fclose(f);
        f = nullptr;
    }
};

class Host : public MachineHost {
public:
    // win/ren: ventana del launcher que se reutiliza (no se destruye al terminar). nullptr = crear una propia.
    bool init(const Ini& ini, const Options& opt, std::string* err, SDL_Window* win = nullptr, SDL_Renderer* ren = nullptr);
    bool quit_app() const { return quit_app_; }
    FrameAction on_vblank(const uint16_t* fb, InputFrame& in) override;
    void shutdown();
    Machine machine;
    Options opt;

private:
    void handle_event(const SDL_Event& e, FrameAction& act);
    uint32_t poll_player(int p);
    void present(const uint16_t* fb);
    void save_screenshot(const uint16_t* fb, const std::string& path);
    std::string state_path(int slot) const { return saves_dir_ + "/ki1_slot" + std::to_string(slot) + ".state"; }
    std::string thumb_path(int slot) const { return saves_dir_ + "/ki1_slot" + std::to_string(slot) + ".png"; }
    // Ranuras de savestate (0-9; a la persona se le muestran 1-10) con miniatura en el menú.
    static constexpr int kSlots = 10;
    struct SlotView { SDL_Texture* tex = nullptr; bool exists = false; std::string when; bool loaded = false; };
    SlotView slots_[kSlots];
    void refresh_slot(int s);
    void free_slots();
    void free_dead_textures();
    std::vector<SDL_Texture*> dead_tex_;   // miniaturas reemplazadas, se liberan al cuadro siguiente
    bool save_slot(int s);
    bool load_slot(int s, FrameAction& act);
    void slots_tab(FrameAction& act);
    void autosave_settings();
    uint64_t last_disk_flush_ = 0;

    // Grabación / reproducción de entradas. Formato binario: "KI1INPUT" + por frame {u64 frame, u32 p1, u32 p2, u32 test}
    struct ScriptLine { uint64_t from, to; uint32_t p1, p2; };
    std::vector<ScriptLine> script_;
    FILE* rec_file_ = nullptr;
    FILE* rep_file_ = nullptr;
    void open_input_files() {
        if (!opt.input_script.empty()) {
            if (FILE* f = fopen_u(path_from_utf8(opt.input_script), "r")) {
                char l[256];
                while (fgets(l, sizeof l, f)) {
                    unsigned long long a, b; unsigned p1, p2;
                    if (l[0] != '#' && sscanf(l, "%llu %llu %x %x", &a, &b, &p1, &p2) == 4) script_.push_back({a, b, p1, p2});
                }
                fclose(f);
            } else fprintf(stderr, "[input] no se pudo abrir %s\n", opt.input_script.c_str());
        }
        if (!opt.record.empty() && (rec_file_ = fopen_u(path_from_utf8(opt.record), "wb"))) fwrite("KI1INPUT", 1, 8, rec_file_);
        if (!opt.replay.empty() && (rep_file_ = fopen_u(path_from_utf8(opt.replay), "rb"))) {
            char m[8];
            if (fread(m, 1, 8, rep_file_) != 8 || memcmp(m, "KI1INPUT", 8) != 0) { fclose(rep_file_); rep_file_ = nullptr; }
        }
    }
    void apply_input_files(uint64_t frame, InputFrame& in) {
        for (auto& s : script_) if (frame >= s.from && frame <= s.to) { in.p1 &= s.p1; in.p2 &= s.p2; }
        if (rep_file_) {
            struct { uint64_t f; uint32_t p1, p2, t; } r;
            if (fread(&r, sizeof r, 1, rep_file_) == 1) { in.p1 = r.p1; in.p2 = r.p2; in.test_switch = r.t != 0; }
            else { fclose(rep_file_); rep_file_ = nullptr; fprintf(stderr, "[input] fin de la repetición\n"); }
        }
        if (rec_file_) {
            struct { uint64_t f; uint32_t p1, p2, t; } r{frame, in.p1, in.p2, in.test_switch ? 1u : 0u};
            fwrite(&r, sizeof r, 1, rec_file_);
        }
    }

    SDL_Window* win_ = nullptr;
    bool owns_window_ = true, quit_app_ = false, inited_ = false;
    SDL_Renderer* ren_ = nullptr;
    SDL_Texture* tex_ = nullptr;
    CrtRenderer crt_;
    std::vector<SDL_Gamepad*> pads_;
    Settings set_;
    Settings saved_;                    // los ajustes tal como están en game.ini (base del autoguardado)
    bool paused_ = false, ff_ = false, test_switch_ = false, service_ = false;
    bool pace_ = true;
    bool pending_first_load_done_ = false;
    // audio
    void pump_audio();
    SDL_AudioStream* audio_ = nullptr;
    double audio_rate_ = 0;
    double audio_latency_ = 0.06;
    WavWriter wav_;
    LowPass lowpass_;
    std::vector<int16_t> abuf_;
    int slot_ = 0;
    uint64_t next_frame_ns_ = 0;
    // KI_FRAMESTATS=1: tiempos por cuadro (emulación, presentación, edad de la entrada) al salir
    struct FrameStat { uint64_t enter, present, done, input; };
    std::vector<FrameStat> fstats_;
    bool fstats_on_ = getenv("KI_FRAMESTATS") != nullptr;
    void report_frame_stats();
    uint64_t fps_t0_ = 0; int fps_frames_ = 0;
    std::string saves_dir_ = "saves", capture_dir_ = "capture";
    std::string title_ = "Killer Instinct (recomp)";
    // menú de ajustes en pantalla (F10 o botón Guide del mando), con ImGui
    struct Menu {
        bool open = false;
        int force_tab = -1;      // pruebas: pestaña a mostrar (0 video y sonido, 1 controles)
        bool focus = true;       // dar el foco a la ventana al abrir (navegación con mando)
    } menu_;
    panels::Ctx menu_ctx_{set_, pads_};
    bool menu_popup_last_ = false;
    FrameAction menu_act_ = FrameAction::Continue;
    void open_menu() { menu_ = Menu{}; menu_.open = true; menu_ctx_.capture_button = -1; }
    void menu_event(const SDL_Event& e, FrameAction& act);
    void menu_draw();
    void apply_video();
    std::string ini_path_;
    std::string render_shot_;
    // online
    NetSession net_;
    bool net_on_ = false;
    std::string net_status_;
    bool start_net(std::string* err);
    bool net_pump_events();
    bool net_room_wait(int stage, const std::string& code);
    void net_present(const uint16_t* fb);
    void net_pace(double extra);
    void update_title(uint64_t frame, uint64_t now);
};

// ------------------------------------------------------------------ configuración
static std::string find_rom(const std::string& dir, const char* tag) {
    std::error_code ec;
    for (auto& e : fs::directory_iterator(path_from_utf8(dir), ec)) {
        std::string n = Ini::lower(path_to_utf8(e.path().filename()));
        if (n.find(tag) != std::string::npos) return path_to_utf8(e.path());
    }
    return "";
}

bool Host::init(const Ini& ini, const Options& o, std::string* err, SDL_Window* win, SDL_Renderer* ren) {
    opt = o;
    inited_ = true;
    owns_window_ = !(win && ren);         // nunca cerrar SDL/ImGui del launcher, ni si falla antes de la ventana
    fs::path base = path_from_utf8(ini.path()).parent_path();
    auto resolve = [&](const std::string& p) { fs::path x = path_from_utf8(p); return path_to_utf8((x.is_absolute() ? x : base / x).lexically_normal()); };

    MachinePaths mp;
    mp.rom = resolve(ini.str("paths.rom", "../killer instinct/U98 - MAIN CODE/U98-l15d"));
    mp.disk = resolve(ini.str("paths.disk", "../killer instinct/HD IMAGE/ki.img"));
    saves_dir_ = resolve(ini.str("paths.saves", "saves"));
    capture_dir_ = resolve(ini.str("paths.capture", "capture"));
    auto make_dir = [&](const fs::path& d) {
        std::error_code ec;
        fs::create_directories(d, ec);
        if (ec) *err = fmt(S::ErrMakeDir, path_to_utf8(d)) + ": " + ec.message();
        return !ec;
    };
    if (opt.data_dir.empty() && (!make_dir(path_from_utf8(saves_dir_)) || !make_dir(path_from_utf8(capture_dir_)))) return false;
    // En red los dos equipos arrancan del disco original (sin auditorías ni ajustes locales) y no
    // se guarda nada: si no, el juego leería datos distintos en cada lado y se desincronizaría.
    mp.disk_overlay = opt.net_mode ? "" : saves_dir_ + "/ki1_disk.ovl";
    std::string sdir = resolve(ini.str("paths.samples", "../killer instinct/SAMPLES"));
    if (opt.data_dir.empty()) for (const char* tag : {"u10", "u11", "u12", "u13", "u33", "u34", "u35", "u36"}) {
        std::string f = find_rom(sdir, tag);
        if (f.empty()) { fprintf(stderr, "[dcs] falta la ROM %s en %s (sin sonido)\n", tag, sdir.c_str()); mp.dcs.clear(); break; }
        mp.dcs.push_back(f);
    }
    if (!opt.data_dir.empty()) {
        // Carpeta de datos (ki_tool import): manda sobre [paths] de game.ini.
        Library lib;
        if (!load_library(path_from_utf8(opt.data_dir), &lib, err)) return false;
        if (!lib.complete()) { *err = fmt(S::ErrIncompleteLib, opt.data_dir); return false; }
        mp.rom = path_to_utf8(lib.rom());
        mp.disk = path_to_utf8(lib.disk());
        saves_dir_ = path_to_utf8(lib.saves());
        if (!make_dir(lib.saves())) return false;
        capture_dir_ = path_to_utf8(path_from_utf8(opt.data_dir) / "capture");
        mp.disk_overlay = opt.net_mode ? "" : path_to_utf8(lib.overlay());
        mp.dcs.clear();
        for (auto& p : lib.sound()) mp.dcs.push_back(path_to_utf8(p));
    }

    set_.load(ini);
    saved_ = set_;
    set_.apply_language();
    machine.set_dsw(set_.dsw());
    machine.set_sound_status_high(ini.flag("sound.status_high", true));
    pace_ = set_.pace;

    if (opt.capture) ki_enable_call_capture();

    if (!SDL_Init(opt.headless ? 0 : (SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))) { *err = SDL_GetError(); return false; }
    if (!opt.headless) {
        if (win && ren) {                     // la ventana del launcher
            win_ = win; ren_ = ren; owns_window_ = false;
            SDL_SetWindowFullscreen(win_, set_.fullscreen);
            SDL_SetWindowTitle(win_, title_.c_str());
        } else {
            int scale = set_.scale;
            win_ = SDL_CreateWindow(title_.c_str(), KI_SCREEN_W * scale, KI_SCREEN_H * scale,
                                    SDL_WINDOW_RESIZABLE | (set_.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
            if (!win_) { *err = SDL_GetError(); return false; }
            if (set_.display > 0) panels::apply_display(win_, set_);
            ren_ = SDL_CreateRenderer(win_, nullptr);
            if (!ren_) { *err = SDL_GetError(); return false; }
        }
        SDL_SetRenderVSync(ren_, set_.vsync ? 1 : 0);
        bool swap = ini.flag("video.swap_rb", false);
        tex_ = SDL_CreateTexture(ren_, swap ? SDL_PIXELFORMAT_XRGB1555 : SDL_PIXELFORMAT_XBGR1555,
                                 SDL_TEXTUREACCESS_STREAMING, KI_SCREEN_W, KI_SCREEN_H);
        if (!tex_) { *err = SDL_GetError(); return false; }
        apply_video();
        if (!ui::init(win_, ren_)) fprintf(stderr, "[ui] no se pudo iniciar la interfaz\n");
        // mandos ya conectados (si el launcher abrió SDL antes, no llegan eventos de conexión)
        int n = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
            for (int i = 0; i < n; ++i) if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) pads_.push_back(g);
            SDL_free(ids);
        }
    }
    ini_path_ = ini.path();

    if (!machine.init(mp, this, err)) return false;
    ki_rec_init(!opt.interp_only && ini.flag("recomp.enabled", true));

    // audio: DCS -> SDL_AudioStream (SDL remuestrea a la frecuencia del dispositivo)
    if (!opt.headless && ini.flag("audio.enabled", true) && machine.dcs().has_roms()) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            SDL_AudioSpec spec{SDL_AUDIO_S16, 1, 31250};
            audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            if (audio_) {
                audio_rate_ = 31250;
                SDL_SetAudioStreamGain(audio_, set_.volume / 100.0f);
                SDL_ResumeAudioStreamDevice(audio_);
            }
        }
        if (!audio_) fprintf(stderr, "[audio] no se pudo abrir la salida de audio: %s\n", SDL_GetError());
        audio_latency_ = std::clamp(ini.num("audio.latency_ms", 60), 20, 500) / 1000.0;
    }
    if (!opt.wav.empty() && !wav_.open(opt.wav, 31250)) fprintf(stderr, "[audio] no se pudo crear %s\n", opt.wav.c_str());
    machine.dcs().set_audio_capture(audio_ != nullptr || wav_.f != nullptr);
    if (!opt.load_state.empty()) machine.request_load(opt.load_state);
    open_input_files();
    if (opt.net_mode) {
        if (opt.net.delay == kDelayFromIni) {
            std::string d = ini.str("net.delay", "auto");
            opt.net.delay = d == "auto" ? -1 : atoi(d.c_str());
        }
        if (opt.net.delay != -1) opt.net.delay = std::clamp(opt.net.delay, 0, 8);
        if (opt.net.room && opt.net.room_server.empty()) opt.net.room_server = ini.str("net.room_server", "");
        if (opt.net.room && opt.net.room_server.empty()) opt.net.room_server = KI1_ROOM_SERVER;
        opt.net.version = KI1_VERSION;
        opt.net.max_rollback = std::clamp(ini.num("net.max_rollback", 8), 1, 14);
        if (opt.net.port <= 0) opt.net.port = ini.num("net.port", 7845);
        if (!start_net(err)) return false;
    }
    next_frame_ns_ = SDL_GetTicksNS();
    fps_t0_ = next_frame_ns_;
    return true;
}

// ------------------------------------------------------------------ entrada
uint32_t Host::poll_player(int p) {
    uint32_t v = 0xFFFFFFFFu;    // activo bajo
    const bool* ks = (opt.headless || !set_.players[p].uses_keyboard()) ? nullptr : SDL_GetKeyboardState(nullptr);
    SDL_Gamepad* gp = !set_.players[p].uses_pad() ? nullptr : (set_.players[p].pad_index >= 0 && set_.players[p].pad_index < (int)pads_.size()) ? pads_[set_.players[p].pad_index] : nullptr;
    bool st_up = false, st_down = false, st_left = false, st_right = false;
    if (gp) {
        int x = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY);
        st_left = x < -set_.deadzone; st_right = x > set_.deadzone; st_up = y < -set_.deadzone; st_down = y > set_.deadzone;
    }
    for (int b = 0; b < B_COUNT; ++b) {
        bool on = ks && set_.players[p].keys[b] != SDL_SCANCODE_UNKNOWN && ks[set_.players[p].keys[b]];
        if (gp) {
            const PadBinding& pb = set_.players[p].pad[b];
            if (pb.is_axis && pb.id >= 0) on |= SDL_GetGamepadAxis(gp, (SDL_GamepadAxis)pb.id) > 16000;
            else if (pb.id >= 0) on |= SDL_GetGamepadButton(gp, (SDL_GamepadButton)pb.id);
            if (b == B_UP) on |= st_up;
            if (b == B_DOWN) on |= st_down;
            if (b == B_LEFT) on |= st_left;
            if (b == B_RIGHT) on |= st_right;
        }
        if (on) v &= ~kButtonBits[b];
    }
    // SOCD: izquierda+derecha = neutro, arriba+abajo = arriba (como un stick real no puede hacerlo)
    if (!(v & 0x100) && !(v & 0x200)) v |= 0x300;
    if (!(v & 0x040) && !(v & 0x080)) v |= 0x080;
    return v;
}

void Host::handle_event(const SDL_Event& e, FrameAction& act) {
    // ImGui (F10) también lleva su lista de mandos: que vea las conexiones de la partida
    if ((e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) && ui::ready()) ui::process_event(e);
    switch (e.type) {
    case SDL_EVENT_QUIT: act = FrameAction::Quit; quit_app_ = true; break;
    case SDL_EVENT_GAMEPAD_ADDED:
        for (auto* g : pads_) if (SDL_GetGamepadID(g) == e.gdevice.which) return;   // ya abierto
        if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) {
            pads_.push_back(g);
            fprintf(stderr, "[input] mando %zu: %s\n", pads_.size() - 1, SDL_GetGamepadName(g));
        }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (size_t i = 0; i < pads_.size(); ++i)
            if (SDL_GetGamepadID(pads_[i]) == e.gdevice.which) { SDL_CloseGamepad(pads_[i]); pads_.erase(pads_.begin() + (long)i); break; }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat) break;
        if (net_on_) {        // en red sólo lo que no toca el estado de la partida
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) act = FrameAction::Quit;
            else if (e.key.scancode == SDL_SCANCODE_F11) { set_.fullscreen = !set_.fullscreen; SDL_SetWindowFullscreen(win_, set_.fullscreen); }
            else if (e.key.scancode == SDL_SCANCODE_F12) { char n[64]; snprintf(n, sizeof n, "shot_%06llu.png", (unsigned long long)machine.frame());
                save_screenshot(nullptr, saves_dir_ + "/" + n); }
            break;
        }
        switch (e.key.scancode) {
        case SDL_SCANCODE_ESCAPE: act = FrameAction::Quit; break;
        case SDL_SCANCODE_F10: open_menu(); break;
        case SDL_SCANCODE_F1: test_switch_ = !test_switch_; fprintf(stderr, "[ui] test switch %s\n", test_switch_ ? "ON" : "OFF"); break;
        case SDL_SCANCODE_F3: machine.set_dsw(set_.dsw()); act = FrameAction::Reset; break;
        case SDL_SCANCODE_F5: save_slot(slot_); break;
        case SDL_SCANCODE_F7: slot_ = (slot_ + 1) % kSlots; ui::toast(fmt(S::SlotSelected, slot_ + 1)); break;
        case SDL_SCANCODE_F8: machine.dump_capture(capture_dir_); break;
        case SDL_SCANCODE_F9: load_slot(slot_, act); break;
        case SDL_SCANCODE_F11:
            set_.fullscreen = !set_.fullscreen;
            SDL_SetWindowFullscreen(win_, set_.fullscreen);
            break;
        case SDL_SCANCODE_F12: { char n[64]; snprintf(n, sizeof n, "shot_%06llu.png", (unsigned long long)machine.frame());
            save_screenshot(nullptr, saves_dir_ + "/" + n); break; }
        case SDL_SCANCODE_P: paused_ = !paused_; break;
        default: break;
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE && !net_on_) open_menu();
        break;
    default: break;
    }
}

// ------------------------------------------------------------------ menú de ajustes (ImGui)
void Host::menu_event(const SDL_Event& e, FrameAction& act) {
    if (e.type == SDL_EVENT_QUIT) { act = FrameAction::Quit; quit_app_ = true; return; }
    if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) { FrameAction dummy = act; handle_event(e, dummy); return; }
    if (menu_ctx_.capturing()) { panels::capture_event(menu_ctx_, e); if (panels::is_release(e)) ui::process_event(e); return; }
    bool close = (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F10) ||
                 (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                  (e.gbutton.button == SDL_GAMEPAD_BUTTON_START || e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE));
    if (close) { menu_.open = false; return; }
    ui::process_event(e);
}

void Host::menu_draw() {
    ui::begin_frame();
    panels::sync_nav(menu_ctx_);
    // Esc / B vuelven al juego, salvo que se esté cerrando una lista desplegable o capturando un botón
    if (!menu_ctx_.nav_blocked() && !menu_popup_last_ && !ImGui::IsAnyItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        menu_.open = false;

    const ImGuiIO& io = ImGui::GetIO();
    const float sc = ImGui::GetStyle().FontScaleDpi;
    const ImVec2 ds = io.DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.94f, 620 * sc), std::min(ds.y * 0.94f, 640 * sc)), ImGuiCond_Always);
    if (menu_.focus) { ImGui::SetNextWindowFocus(); menu_.focus = false; }
    ImGui::Begin("##f10", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored(ui::kTitle, "%s", tr(S::MenuTitle));
    ImGui::Separator();
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
    ImGui::BeginChild("##body", ImVec2(0, -footer));
    menu_ctx_.has_audio = audio_ != nullptr;
    if (ImGui::BeginTabBar("##tabs")) {
        if (ImGui::BeginTabItem(tr(S::TabVideoSound), nullptr, menu_.force_tab == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
            panels::video_audio(menu_ctx_);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr(S::TabControls), nullptr, menu_.force_tab == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
            panels::controls(menu_ctx_);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr(S::TabGame), nullptr, menu_.force_tab == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ui::kHelp, "%s", tr(S::DipsOnReset));
            ImGui::PopTextWrapPos();
            panels::operator_dips(set_);
            if (ImGui::Button(tr(S::ApplyAndReset))) { machine.set_dsw(set_.dsw()); menu_act_ = FrameAction::Reset; menu_.open = false; }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr(S::TabSaves), nullptr, menu_.force_tab == 3 ? ImGuiTabItemFlags_SetSelected : 0)) {
            slots_tab(menu_act_);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    menu_.force_tab = -1;
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button(tr(S::BackToGame))) menu_.open = false;
    ImGui::SameLine();
    if (ImGui::Button(tr(S::ResetGame))) { machine.set_dsw(set_.dsw()); menu_act_ = FrameAction::Reset; menu_.open = false; }
    if (opt.from_launcher) {
        ImGui::SameLine();
        if (ImGui::Button(tr(S::QuitToLauncher))) { menu_act_ = FrameAction::Quit; menu_.open = false; }
    }
    ImGui::TextColored(ui::kHelp, "%s", menu_ctx_.capturing() ? tr(S::CaptureHelp) : tr(S::MenuHelp));
    ImGui::End();
    menu_popup_last_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    ui::draw_toast();
    ui::end_frame();

    // aplicar lo que cambió (después de end_frame, que restaura la presentación lógica)
    if (menu_ctx_.fullscreen_changed) SDL_SetWindowFullscreen(win_, set_.fullscreen);
    if (menu_ctx_.video_changed) apply_video();
    if (menu_ctx_.display_changed) panels::apply_display(win_, set_);
    if (menu_ctx_.volume_changed && audio_) SDL_SetAudioStreamGain(audio_, set_.volume / 100.0f);
    menu_ctx_.fullscreen_changed = menu_ctx_.video_changed = menu_ctx_.volume_changed = menu_ctx_.display_changed = false;
}

// ------------------------------------------------------------------ ranuras de savestate
void Host::refresh_slot(int s) {
    SlotView& v = slots_[s];
    if (v.tex) { dead_tex_.push_back(v.tex); v.tex = nullptr; }
    v.loaded = true;
    v.exists = Machine::state_valid(state_path(s));
    v.when.clear();
    if (!v.exists) return;
    SDL_PathInfo info;
    if (SDL_GetPathInfo(state_path(s).c_str(), &info)) {
        SDL_DateTime dt;
        if (SDL_TimeToDateTime(info.modify_time, &dt, true)) {
            char b[32];
            snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute);
            v.when = b;
        }
    }
    if (ren_) if (SDL_Surface* img = SDL_LoadPNG(thumb_path(s).c_str())) {
        v.tex = SDL_CreateTextureFromSurface(ren_, img);
        if (v.tex) SDL_SetTextureScaleMode(v.tex, SDL_SCALEMODE_LINEAR);
        SDL_DestroySurface(img);
    }
}

void Host::free_slots() {
    for (auto& v : slots_) { if (v.tex) SDL_DestroyTexture(v.tex); v = SlotView{}; }
    free_dead_textures();
}

void Host::free_dead_textures() {
    for (SDL_Texture* t : dead_tex_) SDL_DestroyTexture(t);
    dead_tex_.clear();
}

bool Host::save_slot(int s) {
    bool ok = machine.save_state(state_path(s));
    if (ok) save_screenshot(nullptr, thumb_path(s));
    ui::toast(fmt(ok ? S::SlotSaved : S::SlotSaveFailed, s + 1));
    fprintf(stderr, ok ? "[state] guardado slot %d\n" : "[state] error al guardar slot %d\n", s);
    refresh_slot(s);
    return ok;
}

bool Host::load_slot(int s, FrameAction& act) {
    if (!Machine::state_valid(state_path(s))) { ui::toast(fmt(S::SlotLoadFailed, s + 1)); return false; }
    machine.request_load(state_path(s));
    act = FrameAction::LoadState;
    ui::toast(fmt(S::SlotLoaded, s + 1));
    return true;
}

void Host::slots_tab(FrameAction& act) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(ui::kHelp, "%s", tr(S::SavesHelp));
    ImGui::PopTextWrapPos();
    const float sc = ImGui::GetStyle().FontScaleDpi;
    const float tw = 96 * sc, th = tw * KI_SCREEN_H / KI_SCREEN_W;
    free_dead_textures();                 // el cuadro anterior ya se dibujó
    if (!ImGui::BeginTable("##slots", 2, ImGuiTableFlags_SizingStretchSame)) return;
    for (int s = 0; s < kSlots; ++s) {
        if (!slots_[s].loaded) refresh_slot(s);
        const SlotView& v = slots_[s];
        ImGui::TableNextColumn();
        ImGui::PushID(s);
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (v.tex) ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)v.tex), ImVec2(tw, th));
        else {
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + tw, p.y + th), ImGui::GetColorU32(ImGuiCol_FrameBg));
            ImGui::Dummy(ImVec2(tw, th));
        }
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextColored(s == slot_ ? ui::kTitle : ui::kText, "%s", fmt(S::Slot, s + 1).c_str());
        ImGui::TextColored(ui::kHelp, "%s", v.exists ? v.when.c_str() : tr(S::SlotEmpty));
        if (ImGui::SmallButton(tr(S::SaveHere))) { slot_ = s; save_slot(s); }
        ImGui::SameLine();
        ImGui::BeginDisabled(!v.exists);
        if (ImGui::SmallButton(tr(S::LoadSlot))) { slot_ = s; if (load_slot(s, act)) menu_.open = false; }
        ImGui::EndDisabled();
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void Host::autosave_settings() {
    if (net_on_ || ini_path_.empty()) return;
    if (!set_.save(ini_path_, &saved_)) ui::toast(tr(S::SaveFailed));
    else saved_ = set_;
}

// ------------------------------------------------------------------ video
void Host::apply_video() {
    if (!ren_) return;
    SDL_SetRenderVSync(ren_, set_.vsync ? 1 : 0);
    SDL_SetTextureScaleMode(tex_, set_.filter_linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_SetRenderLogicalPresentation(ren_, KI_SCREEN_W, KI_SCREEN_H,
                                     set_.integer_scale ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE : SDL_LOGICAL_PRESENTATION_LETTERBOX);
}

static uint16_t g_last_fb[KI_SCREEN_W * KI_SCREEN_H];

void Host::present(const uint16_t* fb) {
    if (!ren_) return;
    SDL_UpdateTexture(tex_, nullptr, fb, KI_SCREEN_W * 2);
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    SDL_FRect area;
    if (set_.crt && SDL_GetRenderLogicalPresentationRect(ren_, &area)) {
        // CRT: a una textura intermedia y de ahí a la ventana con una malla curvada
        CrtParams cp = crt_params(set_.crt);
        cp.scan_dark = std::max(cp.scan_dark, set_.scanlines == 1 ? 0.27f : set_.scanlines == 2 ? 0.55f : 0.0f);
        int lw, lh; SDL_RendererLogicalPresentation lm;
        SDL_GetRenderLogicalPresentation(ren_, &lw, &lh, &lm);
        SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        bool ok = crt_.draw(ren_, tex_, area, cp, set_.filter_linear);
        SDL_SetRenderLogicalPresentation(ren_, lw, lh, lm);
        if (!ok) SDL_RenderTexture(ren_, tex_, nullptr, nullptr);
    } else SDL_RenderTexture(ren_, tex_, nullptr, nullptr);
    if (set_.scanlines && !set_.crt) {
        // en píxeles de la ventana: una franja oscura al pie de cada línea del juego
        SDL_FRect r;
        SDL_RendererLogicalPresentation mode;
        int lw, lh;
        SDL_GetRenderLogicalPresentation(ren_, &lw, &lh, &mode);
        if (SDL_GetRenderLogicalPresentationRect(ren_, &r) && r.h >= KI_SCREEN_H * 2) {
            SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            const float s = r.h / KI_SCREEN_H, th = std::max(1.0f, std::floor(s * 0.4f));
            static std::vector<SDL_FRect> lines;
            lines.resize(KI_SCREEN_H);
            for (int y = 0; y < KI_SCREEN_H; ++y) lines[y] = {r.x, std::floor(r.y + (y + 1) * s - th), r.w, th};
            SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren_, 0, 0, 0, set_.scanlines == 1 ? 70 : 140);
            SDL_RenderFillRects(ren_, lines.data(), KI_SCREEN_H);
            SDL_SetRenderLogicalPresentation(ren_, lw, lh, mode);
        }
    }
    if (menu_.open) menu_draw();
    else if (ui::ready() && ui::toast_visible()) { ui::begin_frame(); ui::draw_toast(); ui::end_frame(); }
    if (!render_shot_.empty()) {               // KI_MENU_SHOT: captura de la ventana (pruebas del menú)
        int lw, lh; SDL_RendererLogicalPresentation lm;          // leer la ventana entera, no solo el área 320x240
        SDL_GetRenderLogicalPresentation(ren_, &lw, &lh, &lm);
        SDL_SetRenderLogicalPresentation(ren_, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        if (SDL_Surface* s = SDL_RenderReadPixels(ren_, nullptr)) { SDL_SavePNG(s, render_shot_.c_str()); SDL_DestroySurface(s); }
        SDL_SetRenderLogicalPresentation(ren_, lw, lh, lm);
        render_shot_.clear();
    }
    SDL_RenderPresent(ren_);
}

void Host::save_screenshot(const uint16_t* fb, const std::string& path) {
    if (!fb) fb = g_last_fb;
    SDL_Surface* s = SDL_CreateSurfaceFrom(KI_SCREEN_W, KI_SCREEN_H, SDL_PIXELFORMAT_XBGR1555, (void*)fb, KI_SCREEN_W * 2);
    if (!s) return;
    SDL_Surface* rgb = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24);
    if (rgb) {
        bool png = path.size() > 4 && Ini::lower(path.substr(path.size() - 4)) == ".png";
        if (png) SDL_SavePNG(rgb, path.c_str()); else SDL_SaveBMP(rgb, path.c_str());
        SDL_DestroySurface(rgb);
        fprintf(stderr, "[ui] captura %s\n", path.c_str());
    }
    SDL_DestroySurface(s);
}

void Host::pump_audio() {
    Dcs& d = machine.dcs();
    size_t n = d.samples_available();
    if (!n) return;
    abuf_.resize(n);
    n = d.pull_samples(abuf_.data(), n);
    wav_.write(abuf_.data(), n);
    if (!audio_) return;
    if (ff_ || paused_) return;                       // en avance rápido el audio se descarta
    double rate = d.sample_rate();
    if (rate != audio_rate_) {
        SDL_AudioSpec src{SDL_AUDIO_S16, 1, (int)(rate + 0.5)};
        SDL_SetAudioStreamFormat(audio_, &src, nullptr);
        audio_rate_ = rate;
    }
    // control de latencia: mantener ~audio_latency_ en cola ajustando levemente la velocidad
    const double target = audio_rate_ * 2.0 * audio_latency_;
    int queued = SDL_GetAudioStreamQueued(audio_);
    if (queued > target * 4) { SDL_ClearAudioStream(audio_); queued = 0; }
    double err = ((double)queued - target) / target;
    SDL_SetAudioStreamFrequencyRatio(audio_, (float)std::clamp(1.0 + 0.01 * err, 0.98, 1.02));
    if (set_.sound_filter) {                           // solo lo que suena; el WAV de pruebas queda crudo
        if (lowpass_.rate() != audio_rate_) lowpass_.set_rate(audio_rate_);
        lowpass_.process(abuf_.data(), n);
    }
    SDL_PutAudioStreamData(audio_, abuf_.data(), (int)(n * sizeof(int16_t)));
}

FrameAction Host::on_vblank(const uint16_t* fb, InputFrame& in) {
    if (net_on_) {
        FrameAction a = net_.on_vblank(machine, fb, in);
        if (a == FrameAction::Quit) {
            fprintf(stderr, "[net] fin: frame %llu, %llu rollbacks, %llu frames re-simulados%s\n",
                    (unsigned long long)machine.frame(), (unsigned long long)net_.rollbacks(),
                    (unsigned long long)net_.resim_frames(), net_.desynced() ? ", DESINCRONIZADO" : "");
            net_.stop();
        }
        return a;
    }
    FrameAction act = FrameAction::Continue;
    const uint64_t t_enter = SDL_GetTicksNS();
    pump_audio();
    memcpy(g_last_fb, fb, sizeof g_last_fb);
    uint64_t frame = machine.frame();

    if (!pending_first_load_done_) { pending_first_load_done_ = true; if (!opt.load_state.empty()) return FrameAction::LoadState; }

    // Ritmo: 58.98 Hz como la placa original (Tab = avance rápido). Se espera ANTES de leer la
    // entrada y mostrar la imagen: así la pulsación llega fresca al cuadro siguiente (no envejece
    // durante la espera) y las imágenes salen a intervalos parejos aunque emular tarde distinto.
    if (pace_ && !ff_ && !opt.headless) {
        const uint64_t period = (uint64_t)(1e9 / KI_REFRESH_HZ), t = SDL_GetTicksNS();
        next_frame_ns_ += period;
        if (next_frame_ns_ > t) SDL_DelayPrecise(next_frame_ns_ - t);
        else if (t - next_frame_ns_ > period * 4) next_frame_ns_ = t;
    } else next_frame_ns_ = SDL_GetTicksNS();

    bool menu_seen = false;
    do {
        SDL_Event e;
        while (SDL_PollEvent(&e)) { if (menu_.open) menu_event(e, act); else handle_event(e, act); }
        menu_seen = menu_seen || menu_.open;
        if (act != FrameAction::Continue) break;
        if (paused_ || menu_.open) { present(fb); SDL_Delay(16); next_frame_ns_ = SDL_GetTicksNS(); }
        if (menu_act_ != FrameAction::Continue) { act = menu_act_; menu_act_ = FrameAction::Continue; }
    } while (paused_ || menu_.open);
    if (menu_seen && !menu_.open) autosave_settings();
    // Auditorías y ajustes que el juego escribe en su disco: al archivo cada ~30 s (no solo al salir).
    if (frame - last_disk_flush_ >= 1800) { machine.flush_disk(); last_disk_flush_ = frame; }

    if (!opt.headless) {
        const bool* ks = SDL_GetKeyboardState(nullptr);
        ff_ = ks[SDL_SCANCODE_TAB];
        service_ = ks[SDL_SCANCODE_F2];
    }

    if (const char* ms = getenv("KI_MENU_SHOT"); ms && !opt.headless) {   // KI_MENU_SHOT=frame:base
        long long at = atoll(ms);
        const char* colon = strchr(ms, ':');
        if ((long long)frame == at && colon) {
            std::string base = colon + 1;
            if (const char* sz = getenv("KI_MENU_SHOT_SIZE")) {        // p. ej. 1600x900
                int w = 0, h = 0;
                if (sscanf(sz, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                    SDL_SetWindowSize(win_, w, h); SDL_SyncWindow(win_); SDL_PumpEvents();
                    int ow = 0, oh = 0; SDL_GetRenderOutputSize(ren_, &ow, &oh);
                    fprintf(stderr, "[ui] ventana %dx%d\n", ow, oh);
                }
            }
            Menu saved = menu_;
            open_menu(); menu_.force_tab = 0;
            for (int i = 0; i < 3; ++i) present(fb);                     // ImGui necesita un par de cuadros para medir
            render_shot_ = base + "_main.png"; present(fb);
            menu_.force_tab = 1; menu_ctx_.player = 0; menu_ctx_.capture_button = 2;
            for (int i = 0; i < 3; ++i) present(fb);
            render_shot_ = base + "_ctrl.png"; present(fb);
            menu_ctx_.capture_button = -1;
            menu_.force_tab = 2;
            for (int i = 0; i < 3; ++i) present(fb);
            render_shot_ = base + "_game_tab.png"; present(fb);
            save_slot(kSlots - 1);                                       // una ranura con miniatura
            menu_.force_tab = 3;
            for (int i = 0; i < 3; ++i) present(fb);
            render_shot_ = base + "_saves.png"; present(fb);
            menu_ = saved;
            render_shot_ = base + "_game.png"; present(fb);
        }
    }
    if (!opt.headless && (!ff_ || frame % 4 == 0)) present(fb);
    const uint64_t t_present = SDL_GetTicksNS();
    // La entrada se lee DESPUÉS de presentar: con vsync, presentar espera al monitor y la
    // pulsación tiene que salir fresca hacia el cuadro siguiente.
    if (!opt.headless) SDL_PumpEvents();
    in.p1 = poll_player(0);
    in.p2 = poll_player(1);
    const uint64_t t_input = SDL_GetTicksNS();
    if (service_) in.p1 &= ~0x1000u;          // botón de servicio/test (P1 bit 12)
    in.test_switch = test_switch_;
    apply_input_files(frame, in);
    if (g_ops_from >= 0) g_opstats_on = (long long)frame >= g_ops_from && (long long)frame < g_ops_to;
    if (opt.shot_frame >= 0 && (long long)frame == opt.shot_frame) save_screenshot(fb, opt.shot_path);
    if (opt.save_frame >= 0 && (long long)frame == opt.save_frame)
        fprintf(stderr, machine.save_state(opt.save_path) ? "[state] guardado %s\n" : "[state] error al guardar %s\n", opt.save_path.c_str());
    if (opt.max_frames >= 0 && (long long)frame >= opt.max_frames) act = FrameAction::Quit;

    const uint64_t now = SDL_GetTicksNS();
    if (fstats_on_) fstats_.push_back({t_enter, t_present, SDL_GetTicksNS(), t_input});

    update_title(frame, now);
    if (act == FrameAction::Quit && opt.capture) machine.dump_capture(capture_dir_);
    return act;
}

void Host::update_title(uint64_t frame, uint64_t now) {
    ++fps_frames_;
    if (now - fps_t0_ < 1000000000ull) return;
    double fps = fps_frames_ * 1e9 / (double)(now - fps_t0_);
    char t[320];
    if (net_on_)
        snprintf(t, sizeof t, "%s  |  %.1f fps  |  frame %llu  |  rollbacks %llu  |  %s", title_.c_str(), fps,
                 (unsigned long long)frame, (unsigned long long)net_.rollbacks(), net_status_.c_str());
    else
        snprintf(t, sizeof t, "%s  |  %.1f fps  |  frame %llu  |  rec %llu / interp %llu  |  %s%s  |  %s",
                 title_.c_str(), fps, (unsigned long long)frame, (unsigned long long)ki_rec_stat_rec_calls(),
                 (unsigned long long)ki_rec_stat_interp_calls(), fmt(S::TitleSlot, slot_ + 1).c_str(),
                 test_switch_ ? "  |  TEST" : "", tr(S::TitleHint));
    if (win_) SDL_SetWindowTitle(win_, t);
    else fprintf(stderr, "%s\n", t);
    fps_t0_ = now; fps_frames_ = 0;
}

// ------------------------------------------------------------------ online
bool Host::start_net(std::string* err) {
    NetHooks h;
    h.local_input = [this](int which, uint64_t frame) {
        uint32_t v = poll_player(which);
        // guion de texto: columna p1 para el anfitrión (o el P1 local), p2 para el invitado
        bool col_p2 = which == 1 || opt.net_mode == 2;
        for (auto& s : script_) if (frame >= s.from && frame <= s.to) v &= col_p2 ? s.p2 : s.p1;
        return v;
    };
    h.pump_events = [this]() { return net_pump_events(); };
    h.room_wait = [this](int stage, const std::string& code) { return net_room_wait(stage, code); };
    h.present = [this](const uint16_t* fb) { net_present(fb); };
    h.pace = [this](double extra) { net_pace(extra); };
    h.audio = [this](bool play) {
        if (play) { pump_audio(); return; }
        Dcs& d = machine.dcs();                    // frame re-simulado: sus muestras ya sonaron
        size_t n = d.samples_available();
        if (n) { abuf_.resize(n); d.pull_samples(abuf_.data(), n); }
    };
    h.status = [this](const char* s) {
        net_status_ = s;
        if (win_) SDL_SetWindowTitle(win_, (title_ + "  |  " + net_status_).c_str());
    };
    uint32_t dsw = machine.dsw();
    opt.net.local_test = opt.net_mode == 3;
    opt.net.host = opt.net_mode != 2;
    fprintf(stderr, "[net] calculando la huella de ROM + disco + build...\n");
    uint64_t build = opt.net.local_test ? 0 : net_build_id(machine.content_hash(), KI1_VERSION, KI1_COMMIT);
    std::vector<uint8_t> opdata = machine.operator_blob();
    if (!net_.start(opt.net, build, &dsw, &opdata, std::move(h), err)) return false;
    machine.set_dsw(dsw);                          // el invitado usa los DIPs del anfitrión
    // ...y su zona de operador del disco (el anfitrión se la impone también a sí mismo: simetría).
    if (!opt.net.local_test && !machine.set_operator_blob(opdata)) { *err = tr(S::ErrOperatorZone); return false; }
    net_on_ = true;
    next_frame_ns_ = SDL_GetTicksNS();
    return true;
}

bool Host::net_pump_events() {
    FrameAction act = FrameAction::Continue;
    SDL_Event e;
    if (!opt.headless) while (SDL_PollEvent(&e)) handle_event(e, act);
    if (opt.max_frames >= 0 && (long long)machine.frame() >= opt.max_frames) return false;
    return act != FrameAction::Quit;
}

// Pantalla de espera de la sala: en qué va, el código para pasarle al rival (con Copiar) y Cancelar.
bool Host::net_room_wait(int stage, const std::string& code) {
    bool cancel = false;
    SDL_Event e;
    if (!opt.headless)
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) { quit_app_ = true; cancel = true; }
            else ui::process_event(e);
        }
    if (opt.max_frames >= 0 && (long long)machine.frame() >= opt.max_frames) cancel = true;
    if (opt.headless || !ren_ || !ui::ready()) return !cancel;
    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
    SDL_RenderClear(ren_);
    ui::begin_frame();
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float sc = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(ds.x * 0.94f, 520 * sc), 0), ImGuiCond_Always);
    ImGui::Begin("##sala", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored(ui::kTitle, "%s", tr(S::TabOnline));
    ImGui::Separator();
    static const S texts[] = {S::RoomStun, S::RoomContacting, S::RoomWaiting, S::RoomPunching, S::RoomPunching};
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(tr(texts[std::clamp(stage, 0, 4)]));
    ImGui::PopTextWrapPos();
    if (!code.empty() && stage >= 2) {                     // 2: RoomProgress::Waiting
        ImGui::Spacing();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 3.0f);
        float w = ImGui::CalcTextSize(code.c_str()).x;
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetContentRegionAvail().x - w) * 0.5f));
        ImGui::TextColored(ui::kTitle, "%s", code.c_str());
        ImGui::PopFont();
        ImGui::Spacing();
        if (ImGui::Button(tr(S::RoomCopy))) { SDL_SetClipboardText(code.c_str()); ui::toast(tr(S::RoomCopied)); }
        ImGui::SameLine();
    }
    if (ImGui::Button(tr(S::Cancel)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel = true;
    ImGui::End();
    ui::draw_toast();
    ui::end_frame();
    SDL_RenderPresent(ren_);
    return !cancel;
}

void Host::net_present(const uint16_t* fb) {
    memcpy(g_last_fb, fb, sizeof g_last_fb);
    uint64_t frame = machine.frame();
    if (!opt.headless) present(fb);
    if (opt.shot_frame >= 0 && (long long)frame == opt.shot_frame) save_screenshot(fb, opt.shot_path);
}

void Host::net_pace(double extra) {
    const uint64_t period = (uint64_t)(1e9 / KI_REFRESH_HZ);
    uint64_t now = SDL_GetTicksNS();
    if (pace_ && !opt.headless) {
        next_frame_ns_ += (uint64_t)(period * (1.0 + extra));
        if (next_frame_ns_ > now) SDL_DelayPrecise(next_frame_ns_ - now);
        else if (now - next_frame_ns_ > period * 4) next_frame_ns_ = now;
    } else next_frame_ns_ = now;
    update_title(machine.frame(), SDL_GetTicksNS());
}

void Host::report_frame_stats() {
    if (fstats_.size() < 3) return;
    auto pct = [](std::vector<double> v, double q) { std::sort(v.begin(), v.end()); return v[(size_t)(q * (v.size() - 1))]; };
    std::vector<double> emu, gap, age;
    for (size_t i = 1; i < fstats_.size(); ++i) {
        emu.push_back((fstats_[i].enter - fstats_[i - 1].done) / 1e6);        // emular un cuadro
        gap.push_back((fstats_[i].present - fstats_[i - 1].present) / 1e6);   // entre imágenes
        age.push_back((fstats_[i].enter - fstats_[i - 1].input) / 1e6);      // entrada leída -> fin del cuadro que la usa
    }
    auto line = [&](const char* n, const std::vector<double>& v) {
        fprintf(stderr, "[frames] %-22s p1 %6.2f  p50 %6.2f  p99 %6.2f  max %6.2f ms\n", n, pct(v, .01), pct(v, .5), pct(v, .99), pct(v, 1));
    };
    fprintf(stderr, "[frames] %zu cuadros\n", fstats_.size());
    line("emular", emu); line("entre imagenes", gap); line("edad de la entrada", age);
    int slow = 0; std::string where;
    for (size_t i = 0; i < emu.size(); ++i) if (emu[i] > 1e3 / KI_REFRESH_HZ) { if (slow++ < 40) where += " " + std::to_string(i + 1); }
    fprintf(stderr, "[frames] %d cuadros no alcanzaron a emularse a tiempo:%s\n", slow, where.c_str());
}

void Host::shutdown() {
    if (fstats_on_) report_frame_stats();
    if (!inited_) return;
    inited_ = false;
    if (machine.dcs().sample_rate() > 0) wav_.rate = (uint32_t)(machine.dcs().sample_rate() + 0.5);
    wav_.close();
    if (rec_file_) { fclose(rec_file_); rec_file_ = nullptr; }
    if (rep_file_) { fclose(rep_file_); rep_file_ = nullptr; }
    if (!opt.headless) autosave_settings();          // p. ej. F11 (pantalla completa) durante la partida
    free_slots();
    crt_.release();
    if (audio_) { SDL_DestroyAudioStream(audio_); audio_ = nullptr; }
    for (auto* g : pads_) SDL_CloseGamepad(g);
    pads_.clear();
    if (tex_) { SDL_DestroyTexture(tex_); tex_ = nullptr; }
    if (!owns_window_) return;            // la ventana y SDL siguen siendo del launcher
    ui::shutdown();
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    SDL_Quit();
}

// ------------------------------------------------------------------ main
// Una partida completa. Se puede llamar varias veces en el mismo proceso (launcher, --sessions).
static int run_game(const Options& opt, const Ini& ini, SDL_Window* win, SDL_Renderer* ren, std::string* err, bool* quit_app) {
    auto host = std::make_unique<Host>();
    if (!host->init(ini, opt, err, win, ren)) { host->shutdown(); return 1; }
    if (const char* e = getenv("KI_OPSTATS")) sscanf(e, "%lld:%lld", &g_ops_from, &g_ops_to);
    host->machine.run();
    if (g_ops_from >= 0) ki_opstats_dump();
    if (quit_app) *quit_app = host->quit_app();
    host->shutdown();
    return 0;
}

// Lo que eligió la pestaña Online del launcher.
static void apply_launch_net(const LaunchRequest& r, Options* o) {
    switch (r.net) {
    case LaunchRequest::NetNone: return;
    case LaunchRequest::NetRoomCreate: o->net_mode = 1; o->net.room = true; break;
    case LaunchRequest::NetRoomJoin: o->net_mode = 2; o->net.room = true; o->net.room_code = r.room_code; break;
    case LaunchRequest::NetHostIp: o->net_mode = 1; break;
    case LaunchRequest::NetJoinIp: {
        o->net_mode = 2;
        std::string t = r.peer;
        size_t c = t.rfind(':');
        if (c != std::string::npos) { o->net.port = atoi(t.c_str() + c + 1); t = t.substr(0, c); }
        o->net.peer_addr = t;
        break;
    }
    }
    if (r.delay != kDelayFromIni) o->net.delay = r.delay;
}

// Sin argumentos: launcher en una ventana; "Jugar" corre la partida en la misma ventana y al salir vuelve.
static int run_launcher(const std::string& data_arg) {
    fs::path data = data_arg.empty() ? default_data_dir(exe_dir()) : path_from_utf8(data_arg);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "Error: %s\n", SDL_GetError()); return 1; }
    SDL_Window* win = SDL_CreateWindow(tr(S::AppTitle), KI_SCREEN_W * 3, KI_SCREEN_H * 3, SDL_WINDOW_RESIZABLE);
    SDL_Renderer* ren = win ? SDL_CreateRenderer(win, nullptr) : nullptr;
    if (!ren || !ui::init(win, ren)) {
        std::string e = SDL_GetError();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Killer Instinct recomp", e.c_str(), nullptr);
        SDL_Quit();
        return 1;
    }
    int rc = 0;
    {
        Launcher launcher(win, ren, data);
        // Pruebas: KI_LAUNCHER_AUTOPLAY=n juega n partidas sin pulsar nada (con KI_GAME_FRAMES) y sale;
        // KI_LAUNCHER_SHOT=<base> guarda cada pantalla del launcher (después de esas partidas, si las hay).
        const char* shot = getenv("KI_LAUNCHER_SHOT");
        const char* ap = getenv("KI_LAUNCHER_AUTOPLAY");
        int autoplay = ap ? atoi(ap) : 0;
        if (shot && !ap) launcher.screenshots(shot);
        else {
            for (;;) {
                LaunchRequest r;
                if (ap) { if (autoplay-- <= 0) break; r.kind = LaunchRequest::Play; } else r = launcher.run();
                if (r.kind != LaunchRequest::Play) break;
                Options o;
                o.data_dir = path_to_utf8(data);
                o.ini = path_to_utf8(launcher.ini_path());
                o.from_launcher = true;
                o.net.delay = kDelayFromIni;
                apply_launch_net(r, &o);
                if (const char* f = getenv("KI_GAME_FRAMES")) o.max_frames = atoll(f);
                Ini ini;
                // sin game.ini (carpeta de solo lectura): jugar con la plantilla incluida
                if (!ini.load(o.ini)) ini.load_text(std::string((const char*)kGameExampleIni, kGameExampleIniSize), o.ini);
                std::string err;
                bool quit = false;
                if (run_game(o, ini, win, ren, &err, &quit) != 0) launcher.show_error(err);
                SDL_SetWindowTitle(win, tr(S::AppTitle));
                if (quit) break;
            }
            if (shot && ap) launcher.screenshots(shot);
        }
    }
    ui::shutdown();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}

static void usage() {
    fprintf(stderr,
        "ki1 [opciones]\n"
        "  --config <game.ini>   archivo de configuración (por defecto game.ini junto al exe o en el cwd)\n"
        "  --data <carpeta>      jugar con la carpeta de datos que preparó ki_tool import\n"
        "  --interp              no usar código recompilado (sólo intérprete)\n"
        "  --capture             registrar entradas de función y volcar capture/ al salir (o con F8)\n"
        "  --headless            sin ventana (pruebas automáticas)\n"
        "  --frames <n>          salir tras n frames\n"
        "  --screenshot <n> <f>  guardar el frame n como BMP\n"
        "  --load <state>        cargar un savestate al arrancar\n"
        "  --record <f>          grabar las entradas de cada frame (el núcleo es determinista)\n"
        "  --replay <f>          reproducir entradas grabadas con --record\n"
        "  --input-script <f>    guion de texto: 'desde hasta p1 p2' (hex, activo bajo) por línea\n"
        "  --wav <f>             volcar el audio de la placa DCS a un WAV (también con --headless)\n"
        "  --save-at <n> <f>     guardar un savestate en el frame n (pruebas)\n"
        "  --sessions <n>        pruebas: n partidas seguidas en el mismo proceso (con --headless)\n"
        "  --launcher [--data d] abrir el launcher (también sin argumentos)\n"
        "online (1vs1 con rollback, UDP):\n"
        "  --host [puerto]       ser anfitrión (jugador 1); puerto por defecto 7845\n"
        "  --join <ip[:puerto]>  unirse a un anfitrión (jugador 2)\n"
        "  --room-create         crear una sala con código (sin abrir puertos; ver docs/salas.md)\n"
        "  --room-join <código>  unirse a una sala con el código que te pasaron (p. ej. K7Q-M2X)\n"
        "  --room-server <url>   servidor de salas (por defecto [net] room_server o el del exe)\n"
        "  --delay <n|auto>      frames de retardo de entrada (0-8; auto: según el ping, por defecto)\n"
        "  --rollback-test [n]   prueba local sin red: P1 y P2 locales pasando por el rollback,\n"
        "                        retrocediendo n frames cada 7 (por defecto 6)\n"
        "  --net-lag <ms>        pruebas: latencia artificial de envío\n"
        "  --net-loss <pct>      pruebas: pérdida artificial de paquetes\n");
}

int main(int argc_raw, char** argv_raw) {
    // Argumentos en UTF-8 (rutas con tildes o de otros alfabetos en Windows).
    std::vector<std::string> args = utf8_args(argc_raw, argv_raw);
    std::vector<char*> argvv;
    for (auto& s : args) argvv.push_back(s.data());
    int argc = (int)argvv.size();
    char** argv = argvv.data();
    if (argc == 1) return run_launcher("");
    if (std::string(argv[1]) == "--launcher") return run_launcher(argc >= 4 && std::string(argv[2]) == "--data" ? argv[3] : "");
    Options opt;
    int sessions = 1;
    opt.net.delay = kDelayFromIni;
    opt.net.port = 0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        auto has_num = [&]() { return i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9'; };
        if (a == "--host") { opt.net_mode = 1; if (has_num()) opt.net.port = atoi(next().c_str()); continue; }
        if (a == "--join") {
            opt.net_mode = 2;
            std::string t = next();
            size_t c = t.rfind(':');
            if (c != std::string::npos) { opt.net.port = atoi(t.c_str() + c + 1); t = t.substr(0, c); }
            opt.net.peer_addr = t;
            continue;
        }
        if (a == "--rollback-test") { opt.net_mode = 3; opt.net.forced_rollback = has_num() ? atoi(next().c_str()) : 6; continue; }
        if (a == "--delay") { std::string d = next(); opt.net.delay = d == "auto" ? -1 : atoi(d.c_str()); continue; }
        if (a == "--room-create") { opt.net_mode = 1; opt.net.room = true; continue; }
        if (a == "--room-join") { opt.net_mode = 2; opt.net.room = true; opt.net.room_code = next(); continue; }
        if (a == "--room-server") { opt.net.room_server = next(); continue; }
        if (a == "--net-lag") { opt.net.lag_ms = atoi(next().c_str()); continue; }
        if (a == "--net-loss") { opt.net.loss_pct = atoi(next().c_str()); continue; }
        if (a == "--data") { opt.data_dir = next(); continue; }
        if (a == "--sessions") { sessions = std::max(1, atoi(next().c_str())); continue; }
        if (a == "--config") opt.ini = next();
        else if (a == "--interp") opt.interp_only = true;
        else if (a == "--capture") opt.capture = true;
        else if (a == "--headless") opt.headless = true;
        else if (a == "--frames") opt.max_frames = atoll(next().c_str());
        else if (a == "--screenshot") { opt.shot_frame = atoll(next().c_str()); opt.shot_path = next(); }
        else if (a == "--load") opt.load_state = next();
        else if (a == "--record") opt.record = next();
        else if (a == "--replay") opt.replay = next();
        else if (a == "--input-script") opt.input_script = next();
        else if (a == "--wav") opt.wav = next();
        else if (a == "--save-at") { opt.save_frame = atoll(next().c_str()); opt.save_path = next(); }
        else { usage(); return a == "--help" || a == "-h" ? 0 : 1; }
    }
    opt.net.forced_rollback = std::clamp(opt.net.forced_rollback, 0, 14);
    if (opt.net_mode && !opt.load_state.empty()) { fprintf(stderr, "--load no se puede usar en red (los dos lados deben arrancar igual)\n"); return 1; }
    if (!fs::exists(path_from_utf8(opt.ini))) {
        fs::path ed = exe_dir();
        for (fs::path cand : {ed / "game.ini", ed / ".." / "game.ini", ed / ".." / ".." / "game.ini"})
            if (fs::exists(cand)) { opt.ini = path_to_utf8(cand); break; }
    }
    Ini ini;
    if (!ini.load(opt.ini)) { fprintf(stderr, "No encontré %s (copia config/game.example.ini a game.ini)\n", opt.ini.c_str()); return 1; }

    if (sessions > 1 && !opt.headless) { fprintf(stderr, "--sessions solo con --headless\n"); return 1; }
    for (int k = 0; k < sessions; ++k) {
        Options o = opt;
        if (sessions > 1 && !o.shot_path.empty()) {
            fs::path sp = path_from_utf8(o.shot_path);
            o.shot_path = path_to_utf8(sp.parent_path() / (path_to_utf8(sp.stem()) + "_" + std::to_string(k) + path_to_utf8(sp.extension())));
        }
        std::string err;
        int rc = run_game(o, ini, nullptr, nullptr, &err, nullptr);
        if (rc != 0) {
            fprintf(stderr, "Error: %s\n", err.c_str());
            if (!opt.headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Killer Instinct recomp", err.c_str(), nullptr);
            return rc;
        }
    }
    return 0;
}
