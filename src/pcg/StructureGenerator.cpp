#include "pcg/StructureGenerator.hpp"
namespace sos {
StructureGenerator::StructureGenerator(const Seeds &s)
    : road(SeedRouter::derive(s, Algorithm::Structures, 1)), seeds(s) {}
double StructureGenerator::roadDistance(double x, double z) const {
    double phase = double(road % 4096) * .01;
    auto center = [&](double t) {
        return 9 * std::sin(t * .035 + phase) + 4 * std::sin(t * .064 + phase);
    };
    double a = std::floor(x / 16) * 16, t = (x - a) / 16, b = a + 16;
    auto tangent = [&](double u) { return 16 * (center(u + .5) - center(u - .5)); };
    double curve = (2 * t * t * t - 3 * t * t + 1) * center(a) +
                   (t * t * t - 2 * t * t + t) * tangent(a) +
                   (-2 * t * t * t + 3 * t * t) * center(b) + (t * t * t - t * t) * tangent(b);
    return std::abs(std::remainder(z - curve, 96.));
}
void StructureGenerator::generate(Chunk &c) const {
    auto base = origin(c.coord);
    Random rng(
        SeedRouter::derive(seeds, Algorithm::Structures, 0, c.coord.x, c.coord.z, c.epoch == 2));
    for (int z = 0; z < Cells; ++z) {
        for (int x = 0; x < Cells; ++x) {
            c.occupied[z * Cells + x] =
                roadDistance(base.x + x * Step + 1, base.z + z * Step + 1) < 2.3;
        }
    }
    double x = 10 + 10 * rng.next(), z = 10 + 10 * rng.next();
    if (rng.next() > .46 || c.height(x, z) > 25 || roadDistance(base.x + x, base.z + z) < 7) {
        return;
    }
    auto wall = [&](double wx, double wz, double w, double d) {
        double h = 2 + rng.next() * 3, y = c.height(wx, wz);
        c.structures.push_back({{wx, y + h / 2 - .4, wz}, {w / 2, h / 2 + .4, d / 2}});
        for (int j = 0; j < Cells; ++j) {
            for (int i = 0; i < Cells; ++i) {
                if (std::abs(i * Step + 1 - wx) < w / 2 + 2 &&
                    std::abs(j * Step + 1 - wz) < d / 2 + 2) {
                    c.occupied[j * Cells + i] = true;
                }
            }
        }
    };
    double split = 3 + rng.next() * 3;
    wall(x - 4, z, 1, 5);
    wall(x - 4 + split / 2, z - 2.5, split, 1);
    wall(x - 4 + split, z - 1, 1, 3);
    wall(x + 4, z + 1, 1.2, 1.2);
}
} // namespace sos
