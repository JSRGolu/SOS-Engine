#pragma once
#include "mesh/MarchingCubes.hpp"
namespace sos {
/// Combines the rock isosurface, static masonry and vegetation into a chunk-local mesh.
class ChunkMesher {
  public:
    static void buildInto(Mesh &, const Chunk &, const Seeds &);
    static Mesh build(const Chunk &, const Seeds &);
    static Mesh sphere();
    static void box(Mesh &, Box, Vec3 color);
};
} // namespace sos
