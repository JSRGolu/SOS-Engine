#include "pcg/Noise.hpp"
#include "core/Math.hpp"
#include <bit>
#include <stdexcept>
namespace sos {
double noise(Seed seed, double x, double y, double z) {
    if (!(std::abs(x) < 0x1p62 && std::abs(y) < 0x1p62 && std::abs(z) < 0x1p62))
        throw std::out_of_range("Invalid noise coordinate");
    const auto ix = static_cast<std::int64_t>(std::floor(x)),
               iy = static_cast<std::int64_t>(std::floor(y)),
               iz = static_cast<std::int64_t>(std::floor(z));
    x -= ix;
    y -= iy;
    z -= iz;
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    // Quintic interpolation of hashed lattice gradients has continuous first derivatives.
    auto gradient = [&](int i, int j, int k) {
        Seed h =
            mix(seed ^ mix(ix + i) ^ std::rotl(mix(iy + j), 19) ^ std::rotl(mix(iz + k), 41)) & 15;
        double dx = x - i, dy = y - j, dz = z - k;
        double u = h < 8 ? dx : dy, v = h < 4 ? dy : (h == 12 || h == 14 ? dx : dz);
        return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
    };
    auto row = [&](int j, int k) {
        return std::lerp(gradient(0, j, k), gradient(1, j, k), fade(x));
    };
    return std::lerp(std::lerp(row(0, 0), row(1, 0), fade(y)),
                     std::lerp(row(0, 1), row(1, 1), fade(y)), fade(z));
}
double fbm(Seed seed, double x, double z) {
    double sum = 0, amplitude = 1;
    for (int octave = 0; octave < 4; ++octave) {
        sum += amplitude * noise(seed + octave, x, .37, z);
        amplitude *= .5;
        x *= 2.03;
        z *= 2.03;
    }
    return sum;
}
} // namespace sos
