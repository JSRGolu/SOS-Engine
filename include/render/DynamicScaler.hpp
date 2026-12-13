#pragma once
#include "render/GraphicsSettings.hpp"
#include <algorithm>
namespace sos {
/// Adjusts render scale from GPU pass timings using a moving average, deadband hysteresis and a
/// cooldown between transitions so the image stays stable and ignores CPU stalls.
class DynamicScaler {
    std::size_t index = 0; // Index into GraphicsSettings::scales (0 = 100%, 3 = 50%)
    double emaMs = 0;
    unsigned cooldown = 0;
    unsigned warmup = 16;

  public:
    unsigned cooldownFrames = 45;
    float scaleDownFactor = 1.08f; // Step down when GPU EMA exceeds target * 1.08
    float scaleUpFactor = .72f;    // Step up when GPU EMA drops below target * 0.72

    void reset(float initialScale = 1.f) {
        index = 0;
        for (std::size_t i = 0; i < GraphicsSettings::scales.size(); ++i)
            if (std::abs(GraphicsSettings::scales[i] - initialScale) <
                std::abs(GraphicsSettings::scales[index] - initialScale))
                index = i;
        emaMs = 0;
        cooldown = 0;
        warmup = 16;
    }
    float currentScale() const { return GraphicsSettings::scales[index]; }
    double smoothedGpuMs() const { return emaMs; }
    /// Feed the measured GPU time (Shadow + Scene + Present) in milliseconds.
    float update(double gpuMs, float targetGpuMs) {
        if (gpuMs <= 0 || targetGpuMs <= 0)
            return currentScale();
        emaMs = emaMs <= 0 ? gpuMs : emaMs + (gpuMs - emaMs) * .12;
        if (warmup > 0) {
            --warmup;
            return currentScale();
        }
        if (cooldown > 0) {
            --cooldown;
            return currentScale();
        }
        if (emaMs > targetGpuMs * scaleDownFactor && index + 1 < GraphicsSettings::scales.size()) {
            ++index;
            cooldown = cooldownFrames;
        } else if (emaMs < targetGpuMs * scaleUpFactor && index > 0) {
            --index;
            cooldown = cooldownFrames;
        }
        return currentScale();
    }
};
} // namespace sos
