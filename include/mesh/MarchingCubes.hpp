#pragma once
#include "core/WorldState.hpp"
namespace sos {
struct Vertex {
    float x, y, z, nx, ny, nz, r, g, b;
    bool operator==(const Vertex &) const = default;
};
using Mesh = std::vector<Vertex>;
void triangle(Mesh &, Vec3 a, Vec3 b, Vec3 c, Vec3 color, Vec3 outward);
/// A globally consistent six-tetrahedron subdivision resolves ambiguous marching-cube faces.
class MarchingCubes {
  public:
    static void extractInto(Mesh &, const Chunk &, const Seeds &);
    static Mesh extract(const Chunk &, const Seeds &);
};
} // namespace sos
