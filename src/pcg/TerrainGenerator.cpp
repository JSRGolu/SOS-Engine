#include "pcg/BiomeType.hpp"
#include "pcg/TerrainGenerator.hpp"
#include "pcg/Noise.hpp"
namespace sos {
TerrainGenerator::TerrainGenerator(const Seeds &s)
    : seed(SeedRouter::derive(s, Algorithm::Terrain)), climate(s) {}
double TerrainGenerator::raw(double x, double z, const Climate &b) const {
    double warp = 11 * noise(seed, x * .013, .6, z * .013);
    double relief = fbm(seed, (x + warp) * .025, (z - warp) * .025);
    double ridge = std::pow(std::max(0., 1 - std::abs(fbm(seed + 1, x * .015, z * .015))), 2);
    const double dune = std::sin(x * .18 + z * .05 + warp * .6);
    double elevation = 0;
    for (unsigned i = 0; i < b.size(); ++i) {
        elevation += b[i] * biomeTypes()[i].elevation(relief, ridge, dune);
    }
    return std::lerp(5., elevation, smooth(4, 13, std::hypot(x, z)));
}
double TerrainGenerator::heightAt(double x,double z) const {
    const double center=raw(x,z,climate.at(x,z));
    double height=center;
    for(Vec3 offset : {Vec3{-Step,0,0},Vec3{Step,0,0},Vec3{0,0,-Step},Vec3{0,0,Step}}) {
        const auto wx=x+offset.x,wz=z+offset.z;
        const double delta=raw(wx,wz,climate.at(wx,wz))-center;
        height+=std::copysign(.12*std::max(0.,std::abs(delta)-1.45),delta);
    }
    return height;
}
void TerrainGenerator::generate(Chunk &c) const {
    constexpr int pitch = Width + 2;
    std::array<double, pitch * pitch> halo{};
    Vec3 base = origin(c.coord);
    for (int k = -1; k <= Width; ++k) {
        for (int i = -1; i <= Width; ++i) {
            double x = base.x + i * Step, z = base.z + k * Step;
            auto b = climate.at(x, z);
            halo[(k + 1) * pitch + i + 1] = raw(x, z, b);
            if (i >= 0 && i < Width && k >= 0 && k < Width) {
                c.climate[k * Width + i] = b;
            }
        }
    }
    for (int k = 0; k < Width; ++k) {
        for (int i = 0; i < Width; ++i) {
            int p = (k + 1) * pitch + i + 1;
            double height = halo[p];
            for (int d : {-1, 1, -pitch, pitch}) {
                double delta = halo[p + d] - halo[p];
                height += std::copysign(.12 * std::max(0., std::abs(delta) - 1.45), delta);
            }
            c.heights[k * Width + i] = float(height);
        }
    }
}
} // namespace sos
