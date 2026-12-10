// panels.h — bloques de ajustes que comparten el menú F10 y el launcher.
#pragma once
#include "settings.h"
#include <SDL3/SDL.h>
#include <vector>

namespace panels {
struct Ctx {
    Settings& s;
    const std::vector<SDL_Gamepad*>& pads;
    bool has_audio = true;
    int player = 0;                   // jugador mostrado en Controles
    int capture_button = -1;          // botón esperando tecla/botón (-1 = ninguno)
    // Cuadros tras una captura en que ImGui sigue sin navegación: el botón del mando que la cerró
    // (ImGui lee el mando por sondeo) no debe activar nada ni cerrar el menú.
    int nav_hold = 0;
    bool nav_blocked() const { return capture_button >= 0 || nav_hold > 0; }
    // qué cambió en este cuadro (quien llama lo aplica: ventana, textura, ganancia de audio)
    bool fullscreen_changed = false, video_changed = false, volume_changed = false, display_changed = false;
    bool capturing() const { return capture_button >= 0; }
};

void video_audio(Ctx& c);
void controls(Ctx& c);
void operator_dips(Settings& s);
// Mientras se captura un botón, los eventos van aquí y no a ImGui (Esc cancela sin cerrar nada).
void capture_event(Ctx& c, const SDL_Event& e);
// Activa o desactiva la navegación de ImGui por teclado/mando (se apaga durante la captura).
void sync_nav(Ctx& c);
// Soltar teclas/botones/ratón: ImGui debe verlo aunque se esté capturando, o pierde la siguiente pulsación.
bool is_release(const SDL_Event& e);
// Lleva la ventana al monitor elegido (respetando la pantalla completa).
void apply_display(SDL_Window* win, const Settings& s);
// Fila "etiqueta | control" en una tabla de dos columnas abierta con begin_rows.
bool begin_rows(const char* id);
void row_label(const char* label);
void end_rows();
}
