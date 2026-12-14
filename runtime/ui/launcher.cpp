#include "ui/launcher.h"
#include "ui/imgui_layer.h"
#include "ui/panels.h"
#include "ui/strings.h"
#include "ui/theme.h"
#include "ui/update_check.h"
#include "content/fsutil.h"
#include "content/known.h"
#include "imgui.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#ifndef KI1_VERSION
#define KI1_VERSION "dev"
#endif
#ifndef KI1_COMMIT
#define KI1_COMMIT "local"
#endif
#ifndef KI1_REPO
#define KI1_REPO "MatiasSeb/Killer-Recomped-Arcade"
#endif
#ifndef KI1_ROOM_SERVER
#define KI1_ROOM_SERVER ""
#endif
int net_protocol_version();
std::string room_code_normalize(const std::string& s);     // net/rooms.cpp

namespace fs = std::filesystem;

namespace {
// etiqueta de la barra de progreso de la importación ("roms" / "disco" vienen de library.cpp)
const char* step_text(const std::string& s) {
    if (s == "disco") return tr(S::Disk);
    if (s == "roms") return "ROMs";
    return "";
}

enum Screen { WizWelcome, WizFiles, WizPrepare, Main };
enum Tab { TabPlay, TabOnline, TabControls, TabVideo, TabFiles, TabAbout, TabCount };
const S kTabNames[TabCount] = {S::TabPlay, S::TabOnline, S::TabControls, S::TabVideoSound, S::TabFiles, S::TabAbout};
const Part kParts[] = {Part::Program, Part::U10, Part::U11, Part::U12, Part::U13, Part::U33, Part::U34, Part::U35, Part::U36};

std::string part_key(Part p) { std::string f = part_file(p); return f.substr(0, f.find('.')); }   // "u10"
}

struct Launcher::Impl {
    SDL_Window* win;
    SDL_Renderer* ren;
    fs::path data;
    Settings set;
    std::vector<SDL_Gamepad*> pads;
    panels::Ctx ctx{set, pads};
    Library lib;
    bool have_lib = false;
    ImportJob job;
    UpdateCheck upd;
    std::vector<fs::path> inputs;
    bool scanned = false, install_after_scan = false;
    enum class Pending { None, Scanning, Installing } pending = Pending::None;
    Screen screen = WizWelcome;
    int tab = TabPlay, force_tab = -1;
    bool focus = true, confirm_delete = false;
    std::string error_popup, install_error;
    LaunchRequest::Kind result = LaunchRequest::Quit;
    LaunchRequest net_req;                  // lo que pidió la pestaña Online (NetNone: jugar solo)
    std::string room_server;                // [net] room_server o el que trae el exe
    char code_buf[16] = {}, peer_buf[64] = {};
    bool done = false;
    // lo que entregan los diálogos de archivos (otro hilo)
    // Los diálogos de archivos responden desde otro hilo y pueden hacerlo cuando el launcher ya no
    // existe: el buzón es compartido y sobrevive al launcher.
    struct DlgBox { std::mutex mu; std::vector<fs::path> paths; bool cancelled = false; };
    std::shared_ptr<DlgBox> dlg = std::make_shared<DlgBox>();

    void reload_library() { std::string e; have_lib = load_library(data, &lib, &e); if (!have_lib) lib = Library{}; }
    bool closing = false;
    // Guarda los ajustes; si no se puede, avisa con la ruta (carpeta de solo lectura, disco lleno...).
    void save() {
        std::string e;
        if (ensure_config(data, &e) && set.save(path_to_utf8(config_path(data)))) return;
        ui::toast(std::string(tr(S::SaveFailed)) + ": " + (e.empty() ? path_to_utf8(config_path(data)) : e));
    }
    // Relee game.ini (lo pudo cambiar el F10 durante la partida) y la lista de mandos.
    void reload_settings() {
        Ini ini;
        ini.load(path_to_utf8(config_path(data)));
        set = Settings{};
        set.load(ini);
        room_server = ini.str("net.room_server", "");
        if (room_server.empty()) room_server = KI1_ROOM_SERVER;
        snprintf(peer_buf, sizeof peer_buf, "%s", set.net_last_peer.c_str());
        set.apply_language();
        for (auto* g : pads) SDL_CloseGamepad(g);
        pads.clear();
        int n = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
            for (int i = 0; i < n; ++i) if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) pads.push_back(g);
            SDL_free(ids);
        }
    }

    bool piece_in_lib(Part p) const {
        if (!have_lib) return false;
        return p == Part::Program ? !lib.program_crc.empty() : lib.sound_crc.count(part_key(p)) > 0;
    }
    bool piece_in_scan(Part p) const {
        const ScanResult& r = job.scan_result();
        return scanned && (p == Part::Program ? r.program.has_value() : r.sound.count(p) > 0);
    }
    bool disk_in_lib() const { return have_lib && !lib.disk_sha1.empty(); }
    bool disk_in_scan() const { return scanned && job.scan_result().disk.has_value(); }
    bool all_ready() const {
        for (Part p : kParts) if (!piece_in_lib(p) && !piece_in_scan(p)) return false;
        return disk_in_lib() || disk_in_scan();
    }
    bool anything_new() const {
        if (!scanned) return false;
        const ScanResult& r = job.scan_result();
        return r.program || !r.sound.empty() || r.disk;
    }

    void add_inputs(const std::vector<fs::path>& v) {
        for (auto& p : v) if (std::find(inputs.begin(), inputs.end(), p) == inputs.end()) inputs.push_back(p);
        scanned = false;
        pending = Pending::Scanning;
        job.scan(inputs);
    }
    void start_install() { install_error.clear(); pending = Pending::Installing; job.install(data); }

    static void SDLCALL dialog_cb(void* user, const char* const* files, int) {
        auto* holder = (std::shared_ptr<DlgBox>*)user;
        std::shared_ptr<DlgBox> box = *holder;
        delete holder;
        std::lock_guard<std::mutex> l(box->mu);
        if (!files || !*files) { box->cancelled = true; return; }     // error o cancelado
        for (; *files; ++files) box->paths.push_back(path_from_utf8(*files));
    }
    void choose_folder() { SDL_ShowOpenFolderDialog(dialog_cb, new std::shared_ptr<DlgBox>(dlg), win, nullptr, false); }
    void choose_files() {
        static const SDL_DialogFileFilter f[] = {{"zip, chd, img, bin", "zip;chd;img;bin;raw"}, {"*", "*"}};
        SDL_ShowOpenFileDialog(dialog_cb, new std::shared_ptr<DlgBox>(dlg), win, f, 2, nullptr, true);
    }

    // ------------------------------------------------------------ dibujo
    void piece_table(bool include_scan) {
        if (!ImGui::BeginTable("##pieces", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) return;
        ImGui::TableSetupColumn("p", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        ImGui::TableSetupColumn("e", ImGuiTableColumnFlags_WidthStretch, 0.15f);
        ImGui::TableSetupColumn("d", ImGuiTableColumnFlags_WidthStretch, 0.40f);
        auto row = [](const char* label, bool ok, const std::string& detail) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn(); ImGui::TextColored(ok ? ui::kToast : ui::kError, "%s", tr(ok ? S::PieceOk : S::PieceMissing));
            ImGui::TableNextColumn(); ImGui::TextColored(ui::kValue, "%s", detail.c_str());
        };
        for (Part p : kParts) {
            bool in_scan = include_scan && piece_in_scan(p);
            std::string detail;
            if (p == Part::Program) {
                const KnownRom* k = in_scan ? job.scan_result().program->rom : nullptr;
                if (k) detail = std::string(k->revision) + (k->tested ? "" : std::string(" ") + tr(S::NotTested));
                else if (piece_in_lib(p)) detail = lib.program_revision + (lib.program_tested ? "" : std::string(" ") + tr(S::NotTested));
            }
            row(part_label(p).c_str(), piece_in_lib(p) || in_scan, detail);
        }
        std::string dd;
        if (include_scan && disk_in_scan()) dd = job.scan_result().disk->from.where.empty() ? "" : path_to_utf8(fs::path(path_from_utf8(job.scan_result().disk->from.where)).filename());
        else if (disk_in_lib()) dd = disk_origin_text(lib);
        row(tr(S::Disk), disk_in_lib() || (include_scan && disk_in_scan()), dd);
        ImGui::EndTable();
    }

    // Idioma: "automático" sigue al de Windows. Cambia en el acto y se guarda.
    void language_row() {
        static const char* const ids[] = {"auto", "es", "en"};
        const char* names[] = {tr(S::LangAuto), "Español", "English"};
        int cur = 0;
        for (int i = 0; i < 3; ++i) if (set.language == ids[i]) cur = i;
        if (!panels::begin_rows("##lang")) return;
        panels::row_label(tr(S::Language));
        if (ImGui::BeginCombo("##langsel", names[cur])) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(names[i], i == cur)) { set.language = ids[i]; set.apply_language(); save(); }
            ImGui::EndCombo();
        }
        panels::end_rows();
    }

    bool big_button(const char* label, bool enabled = true) {
        const float sc = ImGui::GetStyle().FontScaleDpi;
        ImGui::BeginDisabled(!enabled);
        bool r = ImGui::Button(label, ImVec2(220 * sc, 0));
        ImGui::EndDisabled();
        return r;
    }

    void draw_wizard() {
        const float sc = ImGui::GetStyle().FontScaleDpi;
        const char* titles[] = {tr(S::WizWelcomeTitle), tr(S::WizFilesTitle), tr(S::WizPrepareTitle)};
        ImGui::TextColored(ui::kHelp, "%d / 3", (int)screen + 1);
        ImGui::SameLine();
        ImGui::TextColored(ui::kTitle, "%s", titles[screen]);
        ImGui::Separator();
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
        ImGui::BeginChild("##wiz", ImVec2(0, -footer));
        ImGui::PushTextWrapPos(0);
        bool can_next = true;
        switch (screen) {
        case WizWelcome:
            ImGui::TextUnformatted(tr(S::WizWelcomeText));
            ImGui::Spacing();
            language_row();
            break;
        case WizFiles:
            ImGui::TextUnformatted(tr(S::WizFilesText));
            ImGui::Spacing();
            if (ImGui::Button(tr(S::ChooseFolder))) choose_folder();
            ImGui::SameLine();
            if (ImGui::Button(tr(S::ChooseFiles))) choose_files();
            ImGui::Spacing();
            if (job.running()) ImGui::TextColored(ui::kHelp, "%s", tr(S::Scanning));
            piece_table(true);
            if (scanned)
                for (auto& is : job.scan_result().issues)
                    ImGui::TextColored(ui::kHelp, "%s: %s", is.where.c_str(), is.message.c_str());
            can_next = !job.running() && (anything_new() || all_ready());
            break;
        case WizPrepare:
            ImGui::TextUnformatted(tr(S::WizPrepareText));
            ImGui::Spacing();
            if (job.running()) {
                ImGui::TextUnformatted(tr(S::Preparing));
                ImGui::ProgressBar((float)job.progress(), ImVec2(-FLT_MIN, 0), step_text(job.step()));
            } else if (!install_error.empty()) {
                ImGui::TextColored(ui::kError, "%s", install_error.c_str());
            } else if (anything_new()) {
                if (big_button(tr(S::Prepare))) start_install();
            }
            piece_table(false);
            can_next = false;
            break;
        default: break;
        }
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::BeginDisabled(screen == WizWelcome || job.running());
        if (ImGui::Button(tr(S::Back), ImVec2(120 * sc, 0))) screen = (Screen)(screen - 1);
        ImGui::EndDisabled();
        if (screen != WizPrepare) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!can_next);
            if (ImGui::Button(tr(S::Next), ImVec2(120 * sc, 0))) screen = (Screen)(screen + 1);
            ImGui::EndDisabled();
        }
    }

    void draw_play() {
        ImGui::Spacing();
        bool ok = have_lib && lib.complete();
        if (big_button(tr(S::Play), ok)) { net_req = LaunchRequest{}; save(); result = LaunchRequest::Play; done = true; }
        if (!ok) ImGui::TextColored(ui::kError, "%s", tr(S::PlayNeedFiles));
        ImGui::Spacing();
        if (panels::begin_rows("##ver")) {
            panels::row_label(tr(S::ProgramVersion));
            auto rev_name = [](const std::string& rev, bool tested) { return rev + (tested ? "" : std::string(" ") + tr(S::NotTested)); };
            if (lib.programs.size() > 1) {          // varias versiones importadas: se elige cuál jugar
                // durante una importación, install() reescribe library.json con su propia copia
                ImGui::BeginDisabled(job.running());
                if (ImGui::BeginCombo("##rev", rev_name(lib.program_revision, lib.program_tested).c_str())) {
                    for (const ProgramInfo& p : lib.programs)
                        if (ImGui::Selectable(rev_name(p.revision, p.tested).c_str(), p.crc == lib.program_crc) && p.crc != lib.program_crc) {
                            std::string e;
                            Library nl;
                            if (select_program(data, p.crc, &nl, &e)) lib = nl; else ui::toast(e);
                        }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
            } else ImGui::TextColored(ui::kValue, "%s", rev_name(lib.program_revision, lib.program_tested).c_str());
            panels::row_label(tr(S::Disk));
            ImGui::TextColored(ui::kValue, "%s", disk_origin_text(lib).c_str());
            panels::end_rows();
        }
        if (ok && !lib.program_tested) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ui::kCapture, "%s", tr(S::UntestedWarning));
            ImGui::PopTextWrapPos();
        }
        ImGui::Spacing();
        ImGui::TextColored(ui::kTitle, "%s", tr(S::OperatorSettings));
        ImGui::Separator();
        panels::operator_dips(set);
    }

    void launch_net(LaunchRequest::Net how) {
        net_req = LaunchRequest{};
        net_req.net = how;
        if (how == LaunchRequest::NetRoomJoin) net_req.room_code = room_code_normalize(code_buf);
        if (how == LaunchRequest::NetJoinIp) { net_req.peer = peer_buf; set.net_last_peer = peer_buf; }
        save();
        result = LaunchRequest::Play;
        done = true;
    }

    // Online: crear una sala o unirse con el código (sin abrir puertos); por IP queda en Avanzado.
    void draw_online() {
        ImGui::Spacing();
        bool ok = have_lib && lib.complete();
        bool has_server = !room_server.empty();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(ui::kHelp, "%s", tr(S::RoomHelp));
        if (!ok) ImGui::TextColored(ui::kError, "%s", tr(S::PlayNeedFiles));
        else if (!has_server) ImGui::TextColored(ui::kCapture, "%s", tr(S::RoomNoServer));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::BeginDisabled(!ok || !has_server);
        if (big_button(tr(S::RoomCreate))) launch_net(LaunchRequest::NetRoomCreate);
        ImGui::Spacing();
        if (panels::begin_rows("##room")) {
            panels::row_label(tr(S::RoomCodeLabel));
            const float sc = ImGui::GetStyle().FontScaleDpi;
            ImGui::SetNextItemWidth(120 * sc);
            bool enter = ImGui::InputTextWithHint("##code", "K7Q-M2X", code_buf, sizeof code_buf,
                                                  ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            bool valid = !room_code_normalize(code_buf).empty();
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button(tr(S::RoomJoin)) || (enter && valid)) launch_net(LaunchRequest::NetRoomJoin);
            ImGui::EndDisabled();
            if (code_buf[0] && !valid) ImGui::TextColored(ui::kHelp, "%s", tr(S::RoomBadCode));
            panels::end_rows();
        }
        ImGui::EndDisabled();
        ImGui::Spacing();
        if (panels::begin_rows("##delay")) {
            panels::row_label(tr(S::NetDelay));
            std::string cur = set.net_delay < 0 ? tr(S::NetDelayAuto) : fmt(S::NetDelayFrames, set.net_delay);
            if (ImGui::BeginCombo("##delay", cur.c_str())) {
                for (int d = -1; d <= 8; ++d) {
                    std::string name = d < 0 ? tr(S::NetDelayAuto) : fmt(S::NetDelayFrames, d);
                    if (ImGui::Selectable(name.c_str(), d == set.net_delay)) { set.net_delay = d; save(); }
                }
                ImGui::EndCombo();
            }
            panels::end_rows();
        }
        ImGui::Spacing();
        if (ImGui::CollapsingHeader(tr(S::NetAdvanced))) {
            ImGui::BeginDisabled(!ok);
            if (big_button(tr(S::NetHostIp))) launch_net(LaunchRequest::NetHostIp);
            if (panels::begin_rows("##ip")) {
                panels::row_label(tr(S::NetAddress));
                const float sc = ImGui::GetStyle().FontScaleDpi;
                ImGui::SetNextItemWidth(180 * sc);
                ImGui::InputTextWithHint("##peer", "203.0.113.7:7845", peer_buf, sizeof peer_buf);
                ImGui::SameLine();
                ImGui::BeginDisabled(!peer_buf[0]);
                if (ImGui::Button(tr(S::NetJoinIp))) launch_net(LaunchRequest::NetJoinIp);
                ImGui::EndDisabled();
                panels::end_rows();
            }
            ImGui::EndDisabled();
        }
    }

    void draw_files() {
        ImGui::PushTextWrapPos(0);
        if (panels::begin_rows("##data")) {
            panels::row_label(tr(S::DataFolder));
            ImGui::TextColored(ui::kValue, "%s", path_to_utf8(data).c_str());
            panels::end_rows();
        }
        ImGui::PopTextWrapPos();
        if (ImGui::Button(tr(S::OpenDataFolder))) {
#ifdef _WIN32
            SDL_OpenURL(path_to_utf8(data).c_str());          // ShellExecute abre la carpeta tal cual (sin escapar # ni %)
#else
            std::string url = "file://";
            for (unsigned char ch : path_to_utf8(data)) {
                if (isalnum(ch) || strchr("/-_.~", ch)) url += (char)ch;
                else { char h[4]; snprintf(h, sizeof h, "%%%02X", ch); url += h; }
            }
            SDL_OpenURL(url.c_str());
#endif
        }
        ImGui::Spacing();
        piece_table(false);
        ImGui::Spacing();
        ImGui::BeginDisabled(job.running());
        if (ImGui::Button(tr(S::ChooseFolder))) { install_after_scan = true; choose_folder(); }
        ImGui::SameLine();
        if (ImGui::Button(tr(S::AddFiles))) { install_after_scan = true; choose_files(); }
        ImGui::EndDisabled();
        if (job.running()) ImGui::ProgressBar((float)job.progress(), ImVec2(-FLT_MIN, 0), step_text(job.step()));
        if (!install_error.empty()) { ImGui::PushTextWrapPos(0); ImGui::TextColored(ui::kError, "%s", install_error.c_str()); ImGui::PopTextWrapPos(); }
        ImGui::Spacing();
        ImGui::Separator();
        if (ImGui::Button(tr(S::DeleteSaves))) { confirm_delete = true; ImGui::OpenPopup("##del"); }
        if (ImGui::BeginPopupModal("##del", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
            ImGui::TextUnformatted(tr(S::ConfirmDeleteSaves));
            if (ImGui::Button(tr(S::Cancel))) { confirm_delete = false; ImGui::CloseCurrentPopup(); }
            ImGui::SetItemDefaultFocus();
            ImGui::SameLine();
            if (ImGui::Button(tr(S::Delete))) {
                std::error_code ec;
                for (auto& e : fs::directory_iterator(data / "saves", ec))
                    if (e.is_regular_file(ec)) fs::remove(e.path(), ec);
                ui::toast(tr(S::SavesDeleted));
                confirm_delete = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void draw_about() {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(ui::kTitle, "%s", tr(S::AppTitle));
        ImGui::Text("%s %s (%s) · %s %d", tr(S::Version), KI1_VERSION, KI1_COMMIT, tr(S::Protocol), net_protocol_version());
        if (ImGui::Button(tr(S::ProjectPage))) SDL_OpenURL("https://github.com/" KI1_REPO);
        ImGui::SameLine();
        ImGui::Checkbox(tr(S::CheckUpdates), &set.check_updates);
        language_row();
        ImGui::Spacing();
        ImGui::TextUnformatted(tr(S::AboutText));
        ImGui::Spacing();
        ImGui::TextColored(ui::kTitle, "%s", tr(S::Licenses));
        ImGui::Separator();
        for (const char* l : {"Dear ImGui — MIT", "Roboto — Apache-2.0", "SDL3 — zlib", "miniz — MIT", "libchdr — BSD-3-Clause",
                              "nlohmann/json — MIT", tr(S::LicLzma), "zstd — BSD-3-Clause", tr(S::LicMame)})
            ImGui::BulletText("%s", l);
        ImGui::PopTextWrapPos();
    }

    void draw_main() {
        if (ImGui::BeginTabBar("##tabs")) {
            for (int t = 0; t < TabCount; ++t) {
                ImGuiTabItemFlags fl = force_tab == t ? ImGuiTabItemFlags_SetSelected : 0;
                if (!ImGui::BeginTabItem(tr(kTabNames[t]), nullptr, fl)) continue;
                if (tab != t) { save(); tab = t; ctx.capture_button = -1; }
                ImGui::BeginChild("##tab");
                switch (t) {
                case TabPlay: draw_play(); break;
                case TabOnline: draw_online(); break;
                case TabControls: panels::controls(ctx); break;
                case TabVideo: panels::video_audio(ctx); break;
                case TabFiles: draw_files(); break;
                case TabAbout: draw_about(); break;
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        force_tab = -1;
    }

    void draw() {
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        const float sc = ImGui::GetStyle().FontScaleDpi;
        ImVec2 size(std::min(ds.x * 0.96f, 760 * sc), std::min(ds.y * 0.96f, 700 * sc));
        ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(size, ImGuiCond_Always);
        if (focus) { ImGui::SetNextWindowFocus(); focus = false; }
        ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextColored(ui::kTitle, "%s", "KILLER INSTINCT");
        ImGui::SameLine();
        ImGui::TextColored(ui::kHelp, "%s", KI1_VERSION);
        if (closing) { ImGui::SameLine(); ImGui::TextColored(ui::kTitle, "%s", tr(S::Finishing)); }
        if (auto n = upd.newer(KI1_VERSION)) {                 // aviso de versión nueva (solo enlace)
            ImGui::TextColored(ui::kToast, "%s %s", tr(S::UpdateAvailable), n->tag.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(tr(S::Download))) SDL_OpenURL(n->url.c_str());
        }
        ImGui::Separator();
        if (screen == Main) draw_main(); else draw_wizard();
        if (!error_popup.empty()) ImGui::OpenPopup("##err");
        if (ImGui::BeginPopupModal("##err", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
            ImGui::TextColored(ui::kError, "%s", tr(S::ErrorTitle));
            ImGui::PushTextWrapPos(560 * sc);
            ImGui::TextUnformatted(error_popup.c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("OK")) { error_popup.clear(); ImGui::CloseCurrentPopup(); }
            ImGui::SetItemDefaultFocus();
            ImGui::EndPopup();
        }
        ImGui::End();
        ui::draw_toast();
    }

    // ------------------------------------------------------------ eventos y trabajo de fondo
    void poll_job() {
        if (job.running()) return;
        if (pending == Pending::Scanning) {
            pending = Pending::None;
            scanned = true;
            if (install_after_scan) {
                install_after_scan = false;
                if (anything_new()) start_install(); else ui::toast(tr(S::NothingNew));
            }
        } else if (pending == Pending::Installing) {
            pending = Pending::None;
            reload_library();
            if (!job.ok()) install_error = job.error();
            else {
                inputs.clear(); scanned = false;
                if (screen != Main && have_lib && lib.complete()) {
                    screen = Main; force_tab = TabControls; focus = true;
                    ui::toast(tr(S::ReadyTryControls));
                }
                else if (screen == Main) ui::toast(tr(S::Ready));
            }
        }
        std::vector<fs::path> got;
        {
            std::lock_guard<std::mutex> l(dlg->mu);
            got.swap(dlg->paths);
            if (dlg->cancelled && got.empty()) install_after_scan = false;   // diálogo cancelado
            dlg->cancelled = false;
        }
        if (!got.empty()) add_inputs(got);
    }

    void handle(const SDL_Event& e) {
        switch (e.type) {
        case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: done = true; result = LaunchRequest::Quit; return;
        case SDL_EVENT_GAMEPAD_ADDED: {
            bool open = false;
            for (auto* g : pads) open = open || SDL_GetGamepadID(g) == e.gdevice.which;
            if (!open) if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads.push_back(g);
            break;
        }
        case SDL_EVENT_GAMEPAD_REMOVED:
            for (size_t i = 0; i < pads.size(); ++i)
                if (SDL_GetGamepadID(pads[i]) == e.gdevice.which) { SDL_CloseGamepad(pads[i]); pads.erase(pads.begin() + (long)i); break; }
            break;
        case SDL_EVENT_DROP_FILE:
            if (e.drop.data) {
                if (screen == Main) install_after_scan = true;
                std::lock_guard<std::mutex> l(dlg->mu);
                dlg->paths.push_back(path_from_utf8(e.drop.data));
            }
            return;
        default: break;
        }
        if (ctx.capturing()) { panels::capture_event(ctx, e); if (panels::is_release(e)) ui::process_event(e); return; }
        ui::process_event(e);
    }

    void frame() {
        panels::sync_nav(ctx);
        SDL_SetRenderDrawColor(ren, 12, 8, 6, 255);
        SDL_RenderClear(ren);
        ui::begin_frame();
        draw();
        ui::end_frame();
        if (ctx.fullscreen_changed) SDL_SetWindowFullscreen(win, set.fullscreen);
        if (ctx.display_changed) panels::apply_display(win, set);
        ctx.fullscreen_changed = ctx.video_changed = ctx.volume_changed = ctx.display_changed = false;
    }
};

Launcher::Launcher(SDL_Window* win, SDL_Renderer* ren, fs::path data_dir) : d_(std::make_unique<Impl>()), data_(std::move(data_dir)) {
    d_->win = win; d_->ren = ren; d_->data = data_;
    std::string err;
    if (!ensure_config(data_, &err)) d_->error_popup = err;
    d_->reload_library();
    d_->screen = decide_start(data_) == StartScreen::Main ? Main : WizWelcome;
    d_->reload_settings();
    if (const char* f = getenv("KI_UPDATE_FAKE"))           // pruebas: simular una versión publicada
        d_->upd.fake(f, std::string("https://github.com/" KI1_REPO "/releases/tag/") + f);
    else if (d_->set.check_updates && !getenv("KI_LAUNCHER_SHOT"))
        d_->upd.start(KI1_REPO);
    panels::apply_display(win, d_->set);
    if (d_->set.fullscreen) SDL_SetWindowFullscreen(win, true);
}

Launcher::~Launcher() { for (auto* g : d_->pads) SDL_CloseGamepad(g); }

void Launcher::show_error(const std::string& msg) { d_->error_popup = msg; }

LaunchRequest Launcher::run() {
    Impl& d = *d_;
    d.done = false;
    d.focus = true;
    d.result = LaunchRequest::Quit;
    d.net_req = LaunchRequest{};
    d.reload_settings();
    SDL_SetRenderLogicalPresentation(d.ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    if (d.screen == Main) { d.reload_library(); if (!(d.have_lib && d.lib.complete())) d.screen = WizWelcome; }
    while (!d.done) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) d.handle(e);
        d.poll_job();
        d.frame();
        SDL_RenderPresent(d.ren);
        SDL_Delay(15);
    }
    // Terminar el trabajo de fondo sin congelar la ventana: el examen se cancela; una instalación
    // termina (no se puede cortar a medias) mientras se sigue dibujando "Terminando…".
    if (d.job.running()) {
        d.closing = true;
        d.job.cancel();
        while (d.job.running()) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {}
            d.frame();
            SDL_RenderPresent(d.ren);
            SDL_Delay(15);
        }
        d.closing = false;
    }
    d.job.wait();
    d.save();
    LaunchRequest r = d.result == LaunchRequest::Play ? d.net_req : LaunchRequest{};
    r.kind = d.result;
    return r;
}

void Launcher::screenshots(const std::string& base) {
    Impl& d = *d_;
    SDL_SetRenderLogicalPresentation(d.ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    auto shot = [&](const std::string& name) {
        for (int i = 0; i < 3; ++i) { SDL_PumpEvents(); d.frame(); SDL_RenderPresent(d.ren); }
        d.frame();
        if (SDL_Surface* s = SDL_RenderReadPixels(d.ren, nullptr)) {
            SDL_SavePNG(s, (base + "_" + name + ".png").c_str());
            SDL_DestroySurface(s);
        }
        SDL_RenderPresent(d.ren);
    };
    Screen keep = d.screen;
    const char* wiz[] = {"wiz1", "wiz2", "wiz3"};
    for (int s = WizWelcome; s <= WizPrepare; ++s) { d.screen = (Screen)s; shot(wiz[s]); }
    d.screen = Main;
    const char* tabs[] = {"jugar", "online", "controles", "video", "archivos", "acerca"};
    for (int t = 0; t < TabCount; ++t) { d.force_tab = t; shot(tabs[t]); }
    d.screen = keep;
}
