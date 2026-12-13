#include "core/WorldState.hpp"
#include <bit>
namespace sos {
std::size_t CoordHash::operator()(Coord c) const noexcept {
    // Hash signed axes independently; rotation avoids x/z reflection collisions.
    return mix(static_cast<Seed>(c.x)) ^ std::rotl(mix(static_cast<Seed>(c.z)), 29);
}
Coord locate(double x, double z) {
    // Keep integer voxel offsets representable in world-space doubles.
    if (!(std::abs(x) < 0x1p51 && std::abs(z) < 0x1p51))
        throw std::out_of_range("Position outside representable world");
    return {static_cast<std::int64_t>(std::floor(x / Side)),
            static_cast<std::int64_t>(std::floor(z / Side))};
}
Vec3 origin(Coord c) {
    constexpr std::int64_t limit = (std::int64_t{1} << 46) + 16; // Includes the streaming halo.
    if (c.x < -limit || c.x > limit || c.z < -limit || c.z > limit)
        throw std::out_of_range("Chunk outside representable world");
    return {double(c.x) * Side, 0, double(c.z) * Side};
}
double ChunkData::height(double x, double z) const {
    if (!std::isfinite(x) || !std::isfinite(z) || heights.size() != Width * Width)
        throw std::out_of_range("Invalid height query");
    x = std::clamp(x / Step, 0., double(Cells));
    z = std::clamp(z / Step, 0., double(Cells));
    int i = std::min(int(x), Cells - 1), k = std::min(int(z), Cells - 1), p = k * Width + i;
    return std::lerp(std::lerp(heights[p], heights[p + 1], float(x - i)),
                     std::lerp(heights[p + Width], heights[p + Width + 1], float(x - i)),
                     float(z - k));
}
const ChunkData *WorldState::find(Coord c) const {
    auto it = index.find(c);
    return it == index.end() ? nullptr : &storage.live()[it->second];
}
void WorldState::publish(const ChunkData &source, const std::vector<Vertex> *mesh) {
    if (notifyingLoad) throw std::logic_error("Cannot replace a borrowed chunk");
    origin(source.coord);
    if (source.heights.size() != Width * Width || source.climate.size() != Width * Width ||
        source.field.size() != Width * Width * (Levels + 1))
        throw std::invalid_argument("Incomplete chunk lattice");
    if (storage.full() && !index.contains(source.coord)) {
        throw std::length_error("Resident pool full");
    }
    auto [it, inserted] = index.try_emplace(source.coord, storage.size());
    bool acquired = false;
    try {
        auto &target = inserted ? storage.acquire() : storage.live()[it->second];
        acquired = inserted;
        // Prepare every allocation before replacing the live revision and its colliders.
        target.structures.reserve(source.structures.size());
        target.plants.reserve(source.plants.size());
        target = source;
    } catch (...) {
        if (acquired) storage.release(it->second);
        if (inserted) index.erase(it);
        throw;
    }
    ChunkData &chunk = storage.live()[it->second];
    const auto revision = chunk.revision;
    struct Borrow {
        bool &flag;
        explicit Borrow(bool &f) : flag(f) { flag = true; }
        ~Borrow() { flag = false; }
    } borrow(notifyingLoad);
    loaded.notify({chunk, mesh, inserted});
    if (chunk.revision != revision) {
        return;
    }
    chunk.dirtyMesh = false;
    chunk.dirtyPhysics = false;
}
void WorldState::invalidate(Coord c, bool mesh, bool physics) {
    auto it = index.find(c);
    if (it == index.end() || (!mesh && !physics)) {
        return;
    }
    auto &data = storage.live()[it->second];
    data.dirtyMesh |= mesh;
    data.dirtyPhysics |= physics;
    ++data.revision;
    ++invalidations;
}
void WorldState::evict(Coord c) {
    if (notifyingLoad) throw std::logic_error("Cannot evict a borrowed chunk");
    auto it = index.find(c);
    if (it == index.end()) {
        return;
    }
    auto slot = it->second;
    index.erase(it);
    storage.release(slot);
    if (slot < storage.size()) {
        index.at(storage.live()[slot].coord) = slot;
    }
    unloaded.notify({c});
}
void WorldState::regenerate(Seeds seeds) {
    while (storage.size()) {
        evict(storage.live().back().coord);
    }
    router.reset(seeds);
    ++invalidations;
    regenerated.notify({seeds});
}
} // namespace sos
