#include "test_main.h"
#include "crt.h"
#include <cmath>

static bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

TEST(crt_levels) {
    CHECK(crt_params(0).curvature == 0 && crt_params(0).mask == 0 && crt_params(0).scan_dark == 0);
    CrtParams a = crt_params(1), b = crt_params(2);
    CHECK(a.curvature > 0 && b.curvature > a.curvature);
    CHECK(a.mask > 0 && b.mask > a.mask);
    CHECK(a.scan_dark > 0 && b.scan_dark > a.scan_dark);
}

TEST(crt_mesh_shape) {
    SDL_FRect dst{100, 50, 640, 480};
    std::vector<SDL_Vertex> v; std::vector<int> idx;
    crt_mesh(dst, crt_params(2), 16, 12, v, idx);
    CHECK(v.size() == 17u * 13u);
    CHECK(idx.size() == 16u * 12u * 6u);
    for (int i : idx) CHECK(i >= 0 && i < (int)v.size());
    // el centro no se mueve y lleva el centro de la textura
    const SDL_Vertex& c = v[6 * 17 + 8];
    CHECK(near(c.position.x, 420) && near(c.position.y, 290));
    CHECK(near(c.tex_coord.x, 0.5f) && near(c.tex_coord.y, 0.5f));
    CHECK(c.color.r > 0.99f);                                // sin oscurecer en el centro
    // todo queda dentro de dst; la esquina se recoge más que la mitad de un borde
    for (auto& x : v) CHECK(x.position.x >= dst.x - 0.01f && x.position.x <= dst.x + dst.w + 0.01f &&
                            x.position.y >= dst.y - 0.01f && x.position.y <= dst.y + dst.h + 0.01f);
    const SDL_Vertex& corner = v[0];
    const SDL_Vertex& top_mid = v[8];
    CHECK(corner.position.y > top_mid.position.y);           // el borde de arriba se arquea hacia afuera
    CHECK(corner.position.x > dst.x);                        // la esquina se recoge
    CHECK(corner.color.r < c.color.r);                       // y se oscurece
    CHECK(near(corner.tex_coord.x, 0) && near(corner.tex_coord.y, 0));
}

TEST(crt_mesh_flat_is_rect) {
    SDL_FRect dst{0, 0, 320, 240};
    std::vector<SDL_Vertex> v; std::vector<int> idx;
    crt_mesh(dst, CrtParams{}, 4, 4, v, idx);
    CHECK(near(v[0].position.x, 0) && near(v[0].position.y, 0));
    CHECK(near(v.back().position.x, 320) && near(v.back().position.y, 240));
}
