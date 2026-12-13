#pragma once
#include "world/ChunkStreamer.hpp"
namespace sos {
/// Optional streaming service. Jobs finish before the scene's terrain store is destroyed.
class ProceduralWorld {
    WorldState &world;
    mutable std::unordered_map<Coord, Mesh, CoordHash> queryMeshes;
    std::vector<Subscription> subscriptions;
    TemporalEngine time;
    ChunkStreamer stream;

  public:
    ProceduralWorld(WorldState &, Seeds, int radius, int budget);
    const Mesh &mesh(const ChunkData &) const;
    void update(Vec3 focus, double dt) {
        stream.setFocus(focus);
        stream.update(dt);
    }
    void nextEpoch() { time.next(); }
    unsigned epoch() const { return time.epoch(); }
};
} // namespace sos
