#pragma once
#include "core/Math.hpp"
#include "render/PostSettings.hpp"
#include <string>
namespace sos {
/// Direction points from a surface toward the sun. Shadow range is the half-width in world units.
struct SceneLighting {
    Vec3 sunDirection{-.6, .82, .35};
    Vec3 sunColor{1, .91, .78};
    float sunIntensity = .83f;
    Vec3 ambient{.24, .29, .36};
    bool shadows = true;
    float shadowRange = 48;
    Vec3 groundFill{.09, .075, .065};
    // Linear-light environment colors. Horizon also supplies the distance fog color.
    Vec3 horizonColor{.48, .57, .60}, zenithColor{.12, .30, .48};
    float fogDistanceScale = 1.f;
    // Milestone D: scalable shadow map resolution and procedural sky environment reflections.
    unsigned shadowResolution = 1024;
    float environmentReflections = 1.f;
    // Milestone E: opt-in two stabilized shadow cascades (for first-person views) and planar water
    // reflection update cadence (1 = every frame).
    int shadowCascades = 4;
    float shadowNearRange = 14.f;
    float shadowFar = 120.f;
    bool contactShadows = true;
    unsigned planarReflectionInterval = 1;
    // IBL / HDRI skybox (v2 Phase 2):
    std::string hdriPath;
    float iblIntensity = 1.0f;
    float iblRotationDeg = 0.0f;
    // Milestone 3: analytic exponential height fog & dynamic atmospheric sky controls.
    float heightFogDensity = 0.f;      // 0 = disabled (preserves legacy distance fog)
    float heightFogBase = 0.f;         // World Y of densest valley mist
    float heightFogFalloff = .20f;     // Vertical exponential decay above heightFogBase
    Vec3 heightFogColor{.58, .66, .74};
    float heightFogSunInscatter = .45f; // Warm forward scattering looking toward low sun
    float cloudCoverage = 0.f;         // 0 = crisp clear sky, 0.3..0.7 = atmospheric clouds
    float cloudSpeed = .018f;
    bool nightStars = false;           // Opt-in starfield & moon when sun dips near/below horizon
    // Milestone B/D/E: exposure, tone mapping, optional bloom, AO and color grading.
    PostSettings post;
};
} // namespace sos
