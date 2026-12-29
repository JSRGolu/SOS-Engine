#pragma once
#include "core/Math.hpp"
#include <cmath>
namespace sos {
/// An omnidirectional point light or directional spotlight centered at the owning entity.
struct PointLightComponent {
    Vec3 color{1, 1, 1};
    float intensity = 1, range = 8;
    // Spotlight parameters (Milestone D). outerConeCos <= -1 means omnidirectional point light.
    Vec3 direction{0, -1, 0};
    float innerConeCos = -1.f;
    float outerConeCos = -1.f;
    bool castsShadow = false;

    bool isSpot() const { return outerConeCos > -0.999f; }
    static PointLightComponent spot(Vec3 color, float intensity, float range, Vec3 direction,
                                    double innerDegrees = 22., double outerDegrees = 36.) {
        PointLightComponent l;
        l.color = color;
        l.intensity = intensity;
        l.range = range;
        l.direction = unit(direction, {0, -1, 0});
        l.innerConeCos = float(std::cos(innerDegrees * pi / 180.));
        l.outerConeCos = float(std::cos(std::max(innerDegrees + 1., outerDegrees) * pi / 180.));
        return l;
    }
};
} // namespace sos
