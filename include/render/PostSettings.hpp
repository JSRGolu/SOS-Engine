#pragma once
#include "core/Math.hpp"
namespace sos {
enum class ToneMap { None, Neutral, Aces };
/// Display presentation and optional post-processing controls.
/// Defaults give neutral exposure and Khronos PBR Neutral tone mapping with bloom and AO off.
struct PostSettings {
    float exposure = 1.f;
    ToneMap toneMap = ToneMap::Neutral;
    // Milestone D: restrained half-resolution bloom for emissive / bright HDR values.
    bool bloom = false;
    float bloomThreshold = 1.15f;
    float bloomIntensity = .22f;
    // Milestone E: optional half-resolution depth-based ambient occlusion for creases and corners.
    bool ambientOcclusion = false;
    float aoRadius = .85f;
    float aoIntensity = .50f;
    // Optional post-tonemap color grading (neutral defaults).
    float saturation = 1.f;
    Vec3 colorGain{1, 1, 1};
    Vec3 colorLift{0, 0, 0};
};
} // namespace sos
