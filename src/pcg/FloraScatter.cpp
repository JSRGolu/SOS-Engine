#include "pcg/BiomeType.hpp"
#include "pcg/FloraScatter.hpp"
namespace sos {
void FloraScatter::scatter(Chunk &c, const Seeds &s) {
    Random rng(SeedRouter::derive(s, Algorithm::Flora, 0, c.coord.x, c.coord.z, c.epoch == 2));
    auto base = origin(c.coord);
    for (int n = 0; n < 120; ++n) {
        double x = 1.7 + rng.next() * (Side - 3.4), z = 1.7 + rng.next() * (Side - 3.4),
               y = c.height(x, z);
        int i = int(x / Step), k = int(z / Step);
        if (c.occupied[k * Cells + i] || std::hypot(base.x + x, base.z + z) < 4 || y > 32) {
            continue;
        }
        double slope = std::hypot(c.height(x + .5, z) - c.height(x - .5, z),
                                  c.height(x, z + .5) - c.height(x, z - .5));
        if (slope > .83) {
            continue;
        }
        int iy = std::clamp(int(std::floor((y - 1 - Bottom) / Step)), 0, Levels);
        if (c.sample(i, iy, k) > 0) {
            continue;
        }
        const auto &b = c.climate[k * Width + i];
        double roll = rng.next();
        unsigned species = 0;
        for (; species < 4; ++species) {
            roll -= b[species] * biomeTypes()[species].density;
            if (roll < 0) {
                break;
            }
        }
        if (species == 4) {
            continue;
        }
        bool crowded = std::any_of(c.plants.begin(), c.plants.end(), [&](const Plant &p) {
            return std::hypot(x - p.base.x, z - p.base.z) < 3.4;
        });
        if (!crowded) {
            c.plants.push_back({{x, y, z},
                                float((2.4 + 3 * rng.next()) * biomeTypes()[species].plantScale),
                                species});
        }
    }
}
} // namespace sos
