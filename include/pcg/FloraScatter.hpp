#pragma once
#include "core/WorldState.hpp"
namespace sos {
/// Places biome-specific species with Poisson disk rejection and a shared occupancy mask.
class FloraScatter {
  public:
    static void scatter(Chunk &, const Seeds &);
};
} // namespace sos
