#pragma once
#include "pcg/BiomeGenerator.hpp"
namespace sos {
/// Builds the biome-weighted global height lattice, including an erosion halo.
class TerrainGenerator {
    Seed seed;
    BiomeGenerator climate;
    double raw(double x, double z, const Climate &) const;

  public:
    explicit TerrainGenerator(const Seeds &);
    double heightAt(double worldX, double worldZ) const;
    void generate(Chunk &) const;
};
} // namespace sos
