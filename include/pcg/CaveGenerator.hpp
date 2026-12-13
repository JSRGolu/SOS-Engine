#pragma once
#include "pcg/StructureGenerator.hpp"
namespace sos {
/// Carves continuous tunnels and reserves solid support beneath roads and masonry.
class CaveGenerator {
  public:
    static double density(Seed seed, Vec3 p, double height, double side, double level, double radius, double protect);
    static Vec3 tunnelProfile(Seed seed, double x, double z);
    static void carve(Chunk &, const Seeds &, const StructureGenerator &);
};
} // namespace sos
