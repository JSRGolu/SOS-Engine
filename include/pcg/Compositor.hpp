#pragma once
#include "core/WorldState.hpp"
namespace sos {
/// Dependency order: climate and height, occupancy, final carved field, vegetation.
class Compositor {
  public:
    /// Reuse cached geological and climatic samples when revisiting an epoch.
    static void restage(Chunk &, const Seeds &, unsigned epoch);
    static void buildInto(ChunkData &, const Seeds &, Coord, unsigned epoch);
    static Chunk build(const Seeds &, Coord, unsigned epoch);
};
} // namespace sos
