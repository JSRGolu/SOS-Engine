#pragma once
#include <array>
#include <cstdint>
namespace sos {
using Seed = std::uint64_t;
enum class Algorithm : unsigned { Biome, Terrain, Caves, Structures, Flora };
struct Seeds {
    Seed world = 0x535441525441ULL;
    std::array<Seed, 5> algorithm{6124, 1408, 7302, 917, 4821};
    void randomize();
    bool operator==(const Seeds &) const = default;
};
Seed mix(Seed value);
/// Derives stateless streams; coordinates and time are included only for local layers.
class SeedRouter {
    Seeds configuration;

  public:
    explicit SeedRouter(Seeds seeds = {}) : configuration(seeds) {}
    const Seeds &seeds() const {
        return configuration;
    }
    void reset(Seeds value) {
        configuration = value;
    }
    static Seed derive(const Seeds &, Algorithm, unsigned layer = 0, std::int64_t cx = 0,
                       std::int64_t cz = 0, unsigned epoch = 0);
};
class Random {
    Seed state;

  public:
    explicit Random(Seed seed) : state(seed) {}
    double next();
};
} // namespace sos
