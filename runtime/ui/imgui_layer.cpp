#include "ui/imgui_layer.h"
#include "ui/theme.h"
#include "embedded.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

namespace ui {
namespace {
SDL_Window* g_win = nullptr;
SDL_Renderer* g_ren = nullptr;
float g_scale = 0;
std::string g_toast;
uint64_t g_toast_until = 0;
// presentación lógica guardada entre begin_frame y end_frame
int g_lw = 0, g_lh = 0;
SDL_RendererLogicalPresentation g_lmode = SDL_LOGICAL_PRESENTATION_DISABLED;
}

bool ready() { return g_win != nullptr; }

void apply_style(float s) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 4; st.FrameRounding = 3; st.TabRounding = 3; st.GrabRounding = 3;
    st.WindowBorderSize = 2; st.FrameBorderSize = 0;
    st.WindowPadding = ImVec2(14, 12); st.ItemSpacing = ImVec2(10, 8); st.FramePadding = ImVec2(8, 5);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kHelp;
    c[ImGuiCol_WindowBg] = kPanelBg;
    c[ImGuiCol_PopupBg] = kPanelBg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Border] = kPanelBorder;
    c[ImGuiCol_FrameBg] = kFrameBg;
    c[ImGuiCol_FrameBgHovered] = kSelBar;
    c[ImGuiCol_FrameBgActive] = kSelBarHover;
    c[ImGuiCol_TitleBg] = kSelBar;
    c[ImGuiCol_TitleBgActive] = kSelBar;
    c[ImGuiCol_Button] = kButton;
    c[ImGuiCol_ButtonHovered] = kSelBar;
    c[ImGuiCol_ButtonActive] = kSelBarHover;
    c[ImGuiCol_Header] = kSelBar;
    c[ImGuiCol_HeaderHovered] = kSelBarHover;
    c[ImGuiCol_HeaderActive] = kSelBarHover;
    c[ImGuiCol_Tab] = kButton;
    c[ImGuiCol_TabHovered] = kSelBarHover;
    c[ImGuiCol_TabSelected] = kSelBar;
    c[ImGuiCol_TabSelectedOverline] = kTitle;
    c[ImGuiCol_CheckMark] = kTitle;
    c[ImGuiCol_SliderGrab] = kTitle;
    c[ImGuiCol_SliderGrabActive] = kValueSel;
    c[ImGuiCol_Separator] = kPanelBorder;
    c[ImGuiCol_PlotHistogram] = kPanelBorder;
    c[ImGuiCol_NavCursor] = kTitle;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);
    st.ScaleAllSizes(s);
    st.FontSizeBase = kFontPx;
    st.FontScaleDpi = s;
    g_scale = s;
}

bool init(SDL_Window* win, SDL_Renderer* ren) {
    if (g_win) return true;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;                    // sin imgui.ini junto al exe
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;            // datos estáticos del ejecutable
    io.Fonts->AddFontFromMemoryTTF((void*)kUiFont, (int)kUiFontSize, kFontPx, &cfg);
    if (!ImGui_ImplSDL3_InitForSDLRenderer(win, ren) || !ImGui_ImplSDLRenderer3_Init(ren)) {
        ImGui::DestroyContext();
        return false;
    }
    g_win = win; g_ren = ren;
    float s = SDL_GetWindowDisplayScale(win);
    apply_style(s > 0 ? s : 1.0f);
    return true;
}

void shutdown() {
    if (!g_win) return;
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_win = nullptr; g_ren = nullptr;
}

bool process_event(const SDL_Event& e) {
    if (!g_win) return false;
    ImGui_ImplSDL3_ProcessEvent(&e);
    const ImGuiIO& io = ImGui::GetIO();
    switch (e.type) {
    case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: case SDL_EVENT_MOUSE_WHEEL:
        return io.WantCaptureMouse;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: case SDL_EVENT_TEXT_INPUT:
        return io.WantCaptureKeyboard;
    default: return false;
    }
}

void begin_frame() {
    float s = SDL_GetWindowDisplayScale(g_win);
    if (s > 0 && s != g_scale) apply_style(s);
    SDL_GetRenderLogicalPresentation(g_ren, &g_lw, &g_lh, &g_lmode);
    SDL_SetRenderLogicalPresentation(g_ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void end_frame() {
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), g_ren);
    SDL_SetRenderLogicalPresentation(g_ren, g_lw, g_lh, g_lmode);
}

void toast(const std::string& msg) { g_toast = msg; g_toast_until = SDL_GetTicks() + (uint64_t)(kToastSeconds * 1000); }

bool toast_visible() { return !g_toast.empty() && SDL_GetTicks() < g_toast_until; }

void draw_toast() {
    if (g_toast.empty() || SDL_GetTicks() >= g_toast_until) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImVec2 ts = ImGui::CalcTextSize(g_toast.c_str());
    ImVec2 p((ds.x - ts.x) * 0.5f, ds.y - ts.y - 16 * g_scale);
    float pad = 8 * g_scale;
    dl->AddRectFilled(ImVec2(p.x - pad, p.y - pad * 0.5f), ImVec2(p.x + ts.x + pad, p.y + ts.y + pad * 0.5f),
                      ImGui::GetColorU32(kPanelBg), 4 * g_scale);
    dl->AddText(p, ImGui::GetColorU32(kToast), g_toast.c_str());
}
}
