#pragma once
#include "core/Math.hpp"
#include "core/SeedRouter.hpp"
#include <array>
#include <unordered_map>
#include <vector>
#include "core/ObjectPool.hpp"
#include "core/Observer.hpp"
namespace sos {
constexpr int Cells = 16, Step = 2, Side = Cells * Step, Bottom = -24, Levels = 44,
              Width = Cells + 1;
struct Coord {
    std::int64_t x{}, z{};
    bool operator==(const Coord &) const = default;
};
struct CoordHash {
    std::size_t operator()(Coord c) const noexcept;
};
Coord locate(double x, double z);
Vec3 origin(Coord c);
using Climate = std::array<float, 4>;
struct Plant {
    Vec3 base;
    float height;
    unsigned kind;
    bool operator==(const Plant &) const = default;
};
struct ChunkData {
    bool dirtyMesh = true, dirtyPhysics = true;
    std::uint64_t revision = 0;
    Coord coord{};
    unsigned epoch{};
    std::vector<float> heights = std::vector<float>(Width * Width);
    std::vector<Climate> climate = std::vector<Climate>(Width * Width);
    std::vector<float> field = std::vector<float>(Width * Width * (Levels + 1));
    std::array<bool, Cells * Cells> occupied{};
    std::vector<Box> structures;
    std::vector<Plant> plants;
    static std::size_t sampleIndex(int x, int y, int z) {
        if (x < 0 || x >= Width || z < 0 || z >= Width || y < 0 || y > Levels)
            throw std::out_of_range("Chunk sample outside lattice");
        return (y * Width + z) * Width + x;
    }
    float &sample(int x, int y, int z) {
        return field.at(sampleIndex(x, y, z));
    }
    float sample(int x, int y, int z) const {
        return field.at(sampleIndex(x, y, z));
    }
    double height(double localX, double localZ) const;
};
using Chunk = ChunkData;
struct Vertex;
struct OnChunkLoaded {
    const ChunkData &chunk;
    const std::vector<Vertex> *mesh;
    bool inserted;
};
struct OnChunkUnloaded {
    Coord coord;
};
struct OnSeedsRegenerated {
    Seeds seeds;
};
/// Resident chunks occupy dense reusable slots. References remain valid only until the next
/// mutation.
class WorldState {
    ObjectPool<ChunkData> storage{35 * 35};
    std::unordered_map<Coord, std::size_t, CoordHash> index;
    bool notifyingLoad = false;
    std::uint64_t invalidations = 0;

  public:
    Signal<OnChunkLoaded> loaded;
    Signal<OnChunkUnloaded> unloaded;
    Signal<OnSeedsRegenerated> regenerated;
    SeedRouter router;
    const ChunkData *find(Coord) const;
    auto residents() const {
        return storage.live();
    }
    std::uint64_t invalidationVersion() const {
        return invalidations;
    }
    void publish(const ChunkData &, const std::vector<Vertex> *mesh = nullptr);
    void invalidate(Coord, bool mesh, bool physics);
    void evict(Coord);
    void regenerate(Seeds);
};
} // namespace sos
