#pragma once
#include "core/WorldState.hpp"
namespace sos {
/// Continuous arterial road with chunk-local BSP masonry and reserved occupancy.
class StructureGenerator {
    Seed road;
    const Seeds &seeds;

  public:
    explicit StructureGenerator(const Seeds &);
    double roadDistance(double x, double z) const;
    void generate(Chunk &) const;
};
} // namespace sos
