#include "pcg/BiomeType.hpp"
namespace sos {
const std::array<BiomeType, 4> &biomeTypes() {
    static constexpr std::array<BiomeType, 4> types{
        {{"GRASSLAND", 5, 7, 0, 0, 0, {.32, .48, .25}, 0, .85, 1},
         {"DESERT", 5, 2, 0, 3, 0, {.84, .66, .4}, 0, .10, .55},
         {"ALPINE", 10, 13, 24, 0, 0, {.42, .46, .46}, 1, .23, .8},
         {"VOLCANIC", 10, 0, 10, 0, 7, {.54, .30, .21}, 0, .07, .25}}};
    return types;
}
double BiomeType::elevation(double relief, double ridge, double dune) const {
    return base + reliefScale * relief + ridgeScale * ridge + duneScale * dune +
           mesaScale * std::tanh(3 * relief);
}
Vec3 BiomeType::surface(double snow) const {
    const float t = float(snow * snowCover);
    return color * (1.f - t) + Vec3{.92f, .95f, .94f} * t;
}
} // namespace sos
