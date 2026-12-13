#pragma once
#include "core/WorldState.hpp"
namespace sos {
/// Smooth weights for grassland, dunes, alpine and volcanic terrain, in that order.
class BiomeGenerator {
    Seed temperature, moisture;

  public:
    explicit BiomeGenerator(const Seeds &);
    Climate at(double x, double z) const;
};
} // namespace sos
