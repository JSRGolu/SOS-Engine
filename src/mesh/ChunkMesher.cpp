#include "mesh/ChunkMesher.hpp"
namespace sos {
void ChunkMesher::box(Mesh &m, Box b, Vec3 color) {
    Vec3 p[8];
    for (int i = 0; i < 8; ++i) {
        p[i] = b.center + Vec3{(i & 1 ? 1 : -1) * b.half.x, (i & 2 ? 1 : -1) * b.half.y,
                               (i & 4 ? 1 : -1) * b.half.z};
    }
    constexpr int faces[][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 2, 6, 4},
                                {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 3, 7, 6}};
    for (auto &f : faces) {
        auto normal = (p[f[0]] + p[f[2]]) * 0.5f - b.center;
        triangle(m, p[f[0]], p[f[1]], p[f[2]], color, normal);
        triangle(m, p[f[0]], p[f[2]], p[f[3]], color, normal);
    }
}
static void cone(Mesh &m, Vec3 base, double r, double h, Vec3 color) {
    for (int i = 0; i < 7; ++i) {
        auto rim = [&](int k) {
            return Vec3{r * std::cos(k * 2 * pi / 7), 0, r * std::sin(k * 2 * pi / 7)};
        };
        triangle(m, base + rim(i), base + rim(i + 1), base + Vec3{0, h, 0}, color,
                 rim(i) + rim(i + 1));
    }
}
Mesh ChunkMesher::build(const Chunk &c, const Seeds &seeds) {
    Mesh result;
    buildInto(result, c, seeds);
    return result;
}
void ChunkMesher::buildInto(Mesh &m, const Chunk &c, const Seeds &seeds) {
    MarchingCubes::extractInto(m, c, seeds);
    for (auto b : c.structures) {
        box(m, b, {.58, .54, .45});
    }
    for (auto plant : c.plants) {
        auto p = plant.base;
        double h = plant.height;
        if (plant.kind == 1) {
            box(m, {p + Vec3{0, h * .5, 0}, {.17, h * .5, .17}}, {.27, .45, .26});
            box(m, {p + Vec3{.22, h * .55, 0}, {.22, .11, .1}}, {.27, .45, .26});
            box(m, {p + Vec3{.36, h * .65, 0}, {.09, h * .13, .09}}, {.27, .45, .26});
        } else if (plant.kind == 3) {
            cone(m, p, h * .5, h, {.39, .35, .21});
        } else {
            box(m, {p + Vec3{0, h * .16, 0}, {.13, h * .17, .13}}, {.28, .21, .14});
            for (int j = 0; j < 3; ++j) {
                cone(m, p + Vec3{0, h * (.18 + j * .19), 0}, h * (.23 - j * .04), h * .45,
                     plant.kind == 0 ? Vec3{.13, .29, .17} : Vec3{.19, .34, .29});
            }
        }
    }
}
Mesh ChunkMesher::sphere() {
    Mesh m;
    auto point = [](int i, int j) {
        double a = i * pi / 12 - pi / 2, b = j * pi / 10;
        return Vec3{std::cos(a) * std::cos(b), std::sin(a), std::cos(a) * std::sin(b)};
    };
    for (int i = 0; i < 12; ++i) {
        for (int j = 0; j < 20; ++j) {
            auto a = point(i, j), b = point(i + 1, j), c = point(i + 1, j + 1), d = point(i, j + 1);
            triangle(m, a, b, c, {.9, .53, .19}, a + b + c);
            triangle(m, a, c, d, {.9, .53, .19}, a + c + d);
        }
    }
    for (auto &v : m) {
        v.nx=v.x; v.ny=v.y; v.nz=v.z;
    }
    return m;
}
} // namespace sos
