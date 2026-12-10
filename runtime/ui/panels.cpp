#include "ui/panels.h"
#include "ui/imgui_layer.h"
#include "ui/strings.h"
#include "ui/theme.h"
#include "imgui.h"
#include <algorithm>
#include <string>

namespace panels {

bool begin_rows(const char* id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) return false;
    ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthStretch, 0.45f);
    ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    return true;
}
void row_label(const char* label) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
}
void end_rows() { ImGui::EndTable(); }

// Lista desplegable con textos de la tabla.
static bool choice(const char* id, int* v, std::initializer_list<S> names) {
    const S* n = names.begin();
    int count = (int)names.size();
    bool changed = false;
    if (ImGui::BeginCombo(id, tr(n[std::clamp(*v, 0, count - 1)]))) {
        for (int i = 0; i < count; ++i) {
            bool sel = i == *v;
            if (ImGui::Selectable(tr(n[i]), sel)) { *v = i; changed = true; }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

static bool yes_no(const char* id, bool* v) {
    int i = *v ? 0 : 1;
    if (!choice(id, &i, {S::Yes, S::No})) return false;
    *v = i == 0;
    return true;
}

void video_audio(Ctx& c) {
    Settings& s = c.s;
    if (!begin_rows("##va")) return;
    row_label(tr(S::Volume));
    if (c.has_audio) {
        if (ImGui::SliderInt("##vol", &s.volume, 0, 400, "%d %%")) c.volume_changed = true;
    } else ImGui::TextDisabled("%s", tr(S::NoAudio));
    if (c.has_audio) {
        row_label(tr(S::SoundFilter));
        int sf = s.sound_filter ? 1 : 0;
        if (choice("##sfilt", &sf, {S::SoundRaw, S::SoundCabinet})) s.sound_filter = sf == 1;
    }
    row_label(tr(S::Monitor));
    {
        int n = 0;
        SDL_DisplayID* ids = SDL_GetDisplays(&n);
        auto name = [&](int i) -> std::string {
            const char* dn = ids && i < n ? SDL_GetDisplayName(ids[i]) : nullptr;
            return std::to_string(i + 1) + ": " + (dn ? dn : "?");
        };
        if (ImGui::BeginCombo("##disp", name(std::min(s.display, std::max(0, n - 1))).c_str())) {
            for (int i = 0; i < n; ++i)
                if (ImGui::Selectable(name(i).c_str(), i == s.display)) { s.display = i; c.display_changed = true; }
            ImGui::EndCombo();
        }
        SDL_free(ids);
    }
    row_label(tr(S::Fullscreen));
    if (yes_no("##fs", &s.fullscreen)) c.fullscreen_changed = true;
    row_label(tr(S::Filter));
    int f = s.filter_linear ? 0 : 1;
    if (choice("##filter", &f, {S::FilterSmooth, S::FilterSharp})) { s.filter_linear = f == 0; c.video_changed = true; }
    row_label(tr(S::VSync));
    if (yes_no("##vsync", &s.vsync)) c.video_changed = true;
    row_label(tr(S::IntScale));
    if (yes_no("##int", &s.integer_scale)) c.video_changed = true;
    row_label(tr(S::Scanlines));
    choice("##scan", &s.scanlines, {S::ScanNone, S::ScanSoft, S::ScanStrong});
    row_label(tr(S::CrtEffect));
    choice("##crt", &s.crt, {S::CrtOff, S::CrtSoft, S::CrtStrong});
    end_rows();
}

static std::string pad_name(const Ctx& c, int idx) {
    if (idx < 0) return tr(S::PadNone);
    if (idx >= (int)c.pads.size()) return "#" + std::to_string(idx + 1) + " " + tr(S::PadDisconnected);
    const char* n = SDL_GetGamepadName(c.pads[idx]);
    return "#" + std::to_string(idx + 1) + " " + (n ? n : "?");
}

// Prueba en vivo: ¿está pulsado ahora el botón b del jugador p (tecla o mando)?
static bool pressed(const Ctx& c, int p, int b) {
    const PlayerMap& pl = c.s.players[p];
    const bool* ks = SDL_GetKeyboardState(nullptr);
    if (pl.uses_keyboard() && ks && pl.keys[b] != SDL_SCANCODE_UNKNOWN && ks[pl.keys[b]]) return true;
    if (!pl.uses_pad() || pl.pad_index < 0 || pl.pad_index >= (int)c.pads.size() || pl.pad[b].id < 0) return false;
    SDL_Gamepad* g = c.pads[pl.pad_index];
    if (pl.pad[b].is_axis) return SDL_GetGamepadAxis(g, (SDL_GamepadAxis)pl.pad[b].id) > 16000;
    return SDL_GetGamepadButton(g, (SDL_GamepadButton)pl.pad[b].id);
}

void controls(Ctx& c) {
    Settings& s = c.s;
    if (ImGui::RadioButton(tr(S::Player1), c.player == 0)) { c.player = 0; c.capture_button = -1; }
    ImGui::SameLine();
    if (ImGui::RadioButton(tr(S::Player2), c.player == 1)) { c.player = 1; c.capture_button = -1; }
    const int p = c.player;
    PlayerMap& pm = s.players[p];
    if (begin_rows("##pad")) {
        row_label(tr(S::PlayWith));
        int dev = (int)pm.device;
        if (choice("##dev", &dev, {S::DevBoth, S::DevKeyboard, S::DevPad})) pm.device = (InputDevice)dev;
        row_label(tr(S::Pad));
        ImGui::BeginDisabled(!pm.uses_pad());
        int& idx = pm.pad_index;
        if (ImGui::BeginCombo("##padsel", pad_name(c, idx).c_str())) {
            int count = std::max<int>(2, (int)c.pads.size());
            for (int i = -1; i < count; ++i)
                if (ImGui::Selectable(pad_name(c, i).c_str(), i == idx)) idx = i;
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        end_rows();
    }
    if (ImGui::BeginTable("##btns", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthStretch, 0.40f);
        ImGui::TableSetupColumn(tr(S::Keyboard), ImGuiTableColumnFlags_WidthStretch, 0.30f);
        ImGui::TableSetupColumn(tr(S::Pad), ImGuiTableColumnFlags_WidthStretch, 0.30f);
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableNextColumn();
        ImGui::TableNextColumn(); ImGui::TextColored(ui::kHelp, "%s", tr(S::Keyboard));
        ImGui::TableNextColumn(); ImGui::TextColored(ui::kHelp, "%s", tr(S::Pad));
        for (int b = 0; b < B_COUNT; ++b) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(b);
            bool cap = c.capture_button == b;
            if (!cap && pressed(c, p, b)) ImGui::PushStyleColor(ImGuiCol_Text, ui::kToast); else ImGui::PushStyleColor(ImGuiCol_Text, ui::kText);
            if (ImGui::Selectable(tr((S)((int)S::BtnHQ + b)), cap, ImGuiSelectableFlags_SpanAllColumns)) c.capture_button = b;
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            if (cap) ImGui::TextColored(ui::kCapture, "%s", tr(S::PressKey));
            else ImGui::TextColored(pm.uses_keyboard() ? ui::kValue : ui::kHelp, "%s", pm.uses_keyboard() ? s.key_label(p, b).c_str() : "-");
            ImGui::TableNextColumn();
            if (!cap) ImGui::TextColored(pm.uses_pad() ? ui::kValue : ui::kHelp, "%s", pm.uses_pad() ? s.pad_label(p, b).c_str() : "-");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!c.capturing()) ImGui::TextColored(ui::kHelp, "%s", tr(S::TryControls));
    if (!c.capturing() && ImGui::Button(tr(S::ResetControls))) { s.reset_bindings(p); ui::toast(tr(S::ControlsReset)); }
}

void operator_dips(Settings& s) {
    if (!begin_rows("##dips")) return;
    row_label(tr(S::BloodLevel));
    choice("##blood", &s.game.blood_level, {S::BloodNone, S::BloodLow, S::BloodMed, S::BloodHigh});
    row_label(tr(S::BloodColor));
    int bc = s.game.blood_white ? 1 : 0;
    if (choice("##bcol", &bc, {S::BloodRed, S::BloodWhite})) s.game.blood_white = bc == 1;
    row_label(tr(S::Finishers));      yes_no("##fin", &s.game.finishing);
    row_label(tr(S::DemoSounds));     yes_no("##demo", &s.game.demo_sounds);
    row_label(tr(S::Warning));        yes_no("##warn", &s.game.warning);
    row_label(tr(S::FreePlay));       yes_no("##free", &s.game.free_play);
    row_label(tr(S::Coinage));
    ImGui::BeginDisabled(s.game.free_play);
    {
        int cur = 0;
        for (int i = 0; i < kCoinageCount; ++i) if (kCoinage[i].bits == s.game.coinage_bits) cur = i;
        if (ImGui::BeginCombo("##coin", kCoinage[cur].name)) {
            for (int i = 0; i < kCoinageCount; ++i)
                if (ImGui::Selectable(kCoinage[i].name, i == cur)) s.game.coinage_bits = kCoinage[i].bits;
            ImGui::EndCombo();
        }
    }
    ImGui::EndDisabled();
    end_rows();
}

void capture_event(Ctx& c, const SDL_Event& e) {
    if (!c.capturing()) return;
    if (c.s.capture(e, c.player, c.capture_button, c.pads) != Settings::Capture::Ignored) { c.capture_button = -1; c.nav_hold = 12; }
}

bool is_release(const SDL_Event& e) {
    return e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP || e.type == SDL_EVENT_MOUSE_BUTTON_UP;
}

void apply_display(SDL_Window* win, const Settings& s) {
    if (!win) return;
    SDL_DisplayID id = s.display_id();
    bool fs = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0;
    if (fs) SDL_SetWindowFullscreen(win, false);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED_DISPLAY(id), SDL_WINDOWPOS_CENTERED_DISPLAY(id));
    if (fs) SDL_SetWindowFullscreen(win, true);
}

void sync_nav(Ctx& c) {
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiConfigFlags nav = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    if (c.nav_blocked()) io.ConfigFlags &= ~nav; else io.ConfigFlags |= nav;
    if (!c.capturing() && c.nav_hold > 0) --c.nav_hold;
}
}
