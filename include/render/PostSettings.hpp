#pragma once
#include "core/Math.hpp"
namespace sos {
enum class ToneMap { None, Neutral, Aces, AgX };
/// Display presentation and optional post-processing controls.
/// Defaults use Blender 4.0 / Filament AgX tone mapping with neutral grading.
struct PostSettings {
    float exposure = 1.f;
    ToneMap toneMap = ToneMap::AgX;
    // Half-resolution bloom for emissive / bright HDR values.
    bool bloom = false;
    float bloomThreshold = 1.15f;
    float bloomIntensity = .22f;
    // Screen-space ambient occlusion (GTAO/SSAO) for creases and corners.
    bool ambientOcclusion = false;
    float aoRadius = .85f;
    float aoIntensity = .50f;
    // Color grading controls:
    float saturation = 1.f;
    float contrast = 1.f;
    float vibrance = 1.f;
    float temperature = 0.f; // [-1..1] cool..warm
    float tint = 0.f;        // [-1..1] green..magenta
    Vec3 colorGain{1, 1, 1};
    Vec3 colorLift{0, 0, 0};
    // Depth of Field, Vignette, SSR, and TAA:
    bool dofEnabled = false;
    float dofFocusDistance = 8.f;
    float dofBlurScale = 1.f;
    bool vignetteEnabled = false;
    float vignetteStrength = .35f;
    bool ssrEnabled = false;
    bool taaEnabled = false;

    static PostSettings neutral() { return PostSettings{}; }
    static PostSettings stylizedArcade() {
        PostSettings p;
        p.toneMap = ToneMap::AgX;
        p.exposure = 1.05f;
        p.saturation = 1.14f;
        p.contrast = 1.06f;
        p.vibrance = 1.18f;
        p.bloom = true;
        p.bloomThreshold = 1.1f;
        p.bloomIntensity = .20f;
        p.ambientOcclusion = true;
        p.aoIntensity = .35f;
        return p;
    }
    static PostSettings realisticCinema() {
        PostSettings p;
        p.toneMap = ToneMap::AgX;
        p.exposure = 1.0f;
        p.contrast = 1.04f;
        p.bloom = true;
        p.bloomThreshold = 1.25f;
        p.bloomIntensity = .18f;
        p.ambientOcclusion = true;
        p.aoIntensity = .65f;
        p.ssrEnabled = true;
        p.vignetteEnabled = true;
        p.vignetteStrength = .28f;
        return p;
    }
};
} // namespace sos
