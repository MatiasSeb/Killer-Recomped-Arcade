// crt.h — efecto CRT sin shaders: la imagen se dibuja a una textura intermedia (escalada a
// múltiplo entero) con scanlines y máscara de apertura, y esa textura se pega a la ventana con una
// malla curvada (SDL_RenderGeometry) cuyos vértices llevan el oscurecido de los bordes.
#pragma once
#include <SDL3/SDL.h>
#include <vector>

struct CrtParams {
    float curvature = 0;     // cuánto se curva (0 = plana)
    float vignette = 0;      // oscurecido en las esquinas (0..1)
    float scan_dark = 0;     // opacidad de la franja oscura de cada línea (0..1)
    float mask = 0;          // fuerza de la máscara RGB (0 = sin máscara, 1 = franjas puras)
};
CrtParams crt_params(int level);          // 0 no, 1 suave, 2 marcado

// Malla de cols x rows celdas que lleva la textura entera (u,v en 0..1) al rectángulo dst con
// curvatura de tubo (los bordes se arquean hacia afuera; las esquinas se recogen) y el oscurecido
// de los bordes como color de vértice.
void crt_mesh(const SDL_FRect& dst, const CrtParams& p, int cols, int rows,
              std::vector<SDL_Vertex>& verts, std::vector<int>& idx);

// Estado en el renderer: textura intermedia y patrón de máscara.
class CrtRenderer {
public:
    ~CrtRenderer() { release(); }
    // Dibuja `src` (320x240) en `dst` (coordenadas de la ventana, sin presentación lógica).
    bool draw(SDL_Renderer* ren, SDL_Texture* src, const SDL_FRect& dst, const CrtParams& p, bool linear);
    void release();
private:
    SDL_Texture* target_ = nullptr;
    SDL_Texture* mask_ = nullptr;
    int tw_ = 0, th_ = 0;
    float mask_strength_ = -1;
    std::vector<SDL_Vertex> verts_;
    std::vector<int> idx_;
};
