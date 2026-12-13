#include "scene/ProceduralWorld.hpp"
#include "pcg/Compositor.hpp"
namespace sos {
ProceduralWorld::ProceduralWorld(WorldState &w, Seeds seeds, int radius, int budget)
    : world(w), stream(w, time, radius, budget) {
    w.regenerate(seeds);
    subscriptions.push_back(
        w.unloaded.observe([this](const OnChunkUnloaded &e) { queryMeshes.erase(e.coord); }));
    subscriptions.push_back(w.loaded.observe([this](const OnChunkLoaded &e) {
        if (e.chunk.dirtyMesh)
            queryMeshes.erase(e.chunk.coord);
    }));
    // A capsule at the origin touches four tiles; make its first physics tick safe.
    for (int z = -1; z <= 0; ++z)
        for (int x = -1; x <= 0; ++x)
            w.publish(Compositor::build(seeds, {x, z}, 0));
}
const Mesh &ProceduralWorld::mesh(const ChunkData &c) const {
    if (auto i = queryMeshes.find(c.coord); i != queryMeshes.end())
        return i->second;
    return queryMeshes.emplace(c.coord, ChunkMesher::build(c, world.router.seeds())).first->second;
}
} // namespace sos
