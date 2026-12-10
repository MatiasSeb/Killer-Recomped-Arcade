// imgui_layer.h — Dear ImGui sobre la ventana y el renderer SDL del juego.
#pragma once
#include <SDL3/SDL.h>
#include <string>

namespace ui {
bool init(SDL_Window* win, SDL_Renderer* ren);   // idempotente; carga la fuente y el tema
void shutdown();
bool ready();
// Pasa el evento a ImGui. Devuelve true si ImGui lo quiere para sí (ratón/teclado sobre la interfaz).
bool process_event(const SDL_Event& e);
// begin_frame quita la presentación lógica 320x240 del renderer; end_frame dibuja y la restaura.
void begin_frame();
void end_frame();
void apply_style(float dpi_scale);
void toast(const std::string& msg);              // aviso verde al pie, 2,5 s
void draw_toast();
bool toast_visible();
}
