// theme.h — colores de la interfaz. Salen del menú F10 original (SDL_RenderDebugText):
// panel negro translúcido con borde naranja, título ámbar, barra de selección rojiza.
#pragma once
#include "imgui.h"

namespace ui {
constexpr ImVec4 rgba(int r, int g, int b, int a = 255) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

inline constexpr ImVec4 kPanelBg     = rgba(0, 0, 0, 205);
inline constexpr ImVec4 kPanelBorder = rgba(200, 120, 30);
inline constexpr ImVec4 kTitle       = rgba(255, 190, 60);
inline constexpr ImVec4 kSelBar      = rgba(120, 40, 20);
inline constexpr ImVec4 kSelBarHover = rgba(150, 55, 25);
inline constexpr ImVec4 kText        = rgba(210, 210, 210);
inline constexpr ImVec4 kValue       = rgba(150, 190, 230);
inline constexpr ImVec4 kValueSel    = rgba(255, 220, 120);
inline constexpr ImVec4 kCapture     = rgba(255, 220, 80);
inline constexpr ImVec4 kHelp        = rgba(150, 150, 150);
inline constexpr ImVec4 kToast       = rgba(120, 255, 120);
inline constexpr ImVec4 kError       = rgba(255, 110, 90);
inline constexpr ImVec4 kFrameBg     = rgba(45, 25, 15, 230);
inline constexpr ImVec4 kButton      = rgba(80, 30, 15);

inline constexpr float kFontPx = 18.0f;          // tamaño base de letra (se multiplica por la escala de pantalla)
inline constexpr float kToastSeconds = 2.5f;
}
