#pragma once
#include "core/Math.hpp"
#include <array>
namespace sos {
/// Intrinsic terrain, material and recruitment rules. Samples store only blend weights.
struct BiomeType {
    const char *name;
    double base, reliefScale, ridgeScale, duneScale, mesaScale;
    Vec3 color;
    double snowCover, density, plantScale;
    double elevation(double relief, double ridge, double dune) const;
    Vec3 surface(double snow) const;
};
const std::array<BiomeType, 4> &biomeTypes();
} // namespace sos
