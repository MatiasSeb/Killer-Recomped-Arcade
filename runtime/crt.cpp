#include "crt.h"
#include <algorithm>
#include <cmath>

CrtParams crt_params(int level) {
    CrtParams p;
    if (level == 1) { p.curvature = 0.03f; p.vignette = 0.25f; p.scan_dark = 0.22f; p.mask = 0.18f; }
    if (level >= 2) { p.curvature = 0.07f; p.vignette = 0.45f; p.scan_dark = 0.40f; p.mask = 0.35f; }
    return p;
}

void crt_mesh(const SDL_FRect& dst, const CrtParams& p, int cols, int rows,
              std::vector<SDL_Vertex>& verts, std::vector<int>& idx) {
    verts.clear();
    idx.clear();
    const float cx = dst.x + dst.w * 0.5f, cy = dst.y + dst.h * 0.5f;
    for (int j = 0; j <= rows; ++j)
        for (int i = 0; i <= cols; ++i) {
            const float u = (float)i / cols, v = (float)j / rows;
            const float x = u * 2 - 1, y = v * 2 - 1;          // -1..1 desde el centro
            const float r2 = (x * x + y * y) * 0.5f;            // 0 en el centro, 1 en las esquinas
            const float f = 1 - p.curvature * r2;               // las esquinas se recogen más que los bordes
            const float shade = 1 - p.vignette * std::pow(r2, 1.5f);
            SDL_Vertex vx;
            vx.position = {cx + x * f * dst.w * 0.5f, cy + y * f * dst.h * 0.5f};
            vx.color = {shade, shade, shade, 1};
            vx.tex_coord = {u, v};
            verts.push_back(vx);
        }
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i) {
            int a = j * (cols + 1) + i, b = a + 1, c = a + cols + 1, d = c + 1;
            idx.insert(idx.end(), {a, b, c, b, d, c});
        }
}

void CrtRenderer::release() {
    if (target_) SDL_DestroyTexture(target_);
    if (mask_) SDL_DestroyTexture(mask_);
    target_ = mask_ = nullptr;
    tw_ = th_ = 0;
    mask_strength_ = -1;
}

bool CrtRenderer::draw(SDL_Renderer* ren, SDL_Texture* src, const SDL_FRect& dst, const CrtParams& p, bool linear) {
    // La textura intermedia es un múltiplo entero de 320x240 cercano al tamaño final: así cada
    // línea del juego tiene varias filas para su scanline y cada franja de la máscara cae en un píxel.
    const int s = std::clamp((int)std::ceil(dst.h / 240.0f), 2, 6);
    if (!target_ || tw_ != 320 * s) {
        if (target_) SDL_DestroyTexture(target_);
        tw_ = 320 * s; th_ = 240 * s;
        target_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, tw_, th_);
        if (!target_) return false;
        SDL_SetTextureScaleMode(target_, SDL_SCALEMODE_LINEAR);
    }
    if (!mask_ || mask_strength_ != p.mask) {
        if (mask_) SDL_DestroyTexture(mask_);
        mask_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, 3, 1);
        if (!mask_) return false;
        const uint8_t m = (uint8_t)std::lround(255 * (1 - p.mask));
        const uint8_t px[12] = {255, m, m, 255, m, 255, m, 255, m, m, 255, 255};   // R, G, B (ABGR8888 = R,G,B,A en memoria)
        SDL_UpdateTexture(mask_, nullptr, px, 12);
        SDL_SetTextureScaleMode(mask_, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(mask_, SDL_BLENDMODE_MOD);
        mask_strength_ = p.mask;
    }
    SDL_Texture* prev = SDL_GetRenderTarget(ren);
    if (!SDL_SetRenderTarget(ren, target_)) return false;
    SDL_SetTextureScaleMode(src, linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_RenderTexture(ren, src, nullptr, nullptr);
    if (p.scan_dark > 0) {
        const float band = std::max(1.0f, std::round(s * 0.4f));
        std::vector<SDL_FRect> lines(240);
        for (int y = 0; y < 240; ++y) lines[y] = {0, (float)((y + 1) * s) - band, (float)tw_, band};
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, (uint8_t)std::lround(255 * p.scan_dark));
        SDL_RenderFillRects(ren, lines.data(), (int)lines.size());
    }
    if (p.mask > 0) SDL_RenderTextureTiled(ren, mask_, nullptr, 1.0f, nullptr);
    SDL_SetRenderTarget(ren, prev);
    crt_mesh(dst, p, 32, 24, verts_, idx_);
    // la máscara y las scanlines quitan luz: se devuelve una parte (lo más claro satura, como en un tubo)
    float scale = 1;
    SDL_GetRenderColorScale(ren, &scale);
    SDL_SetRenderColorScale(ren, scale * (1 + 0.5f * (p.scan_dark + p.mask)));
    bool ok = SDL_RenderGeometry(ren, target_, verts_.data(), (int)verts_.size(), idx_.data(), (int)idx_.size());
    SDL_SetRenderColorScale(ren, scale);
    return ok;
}
