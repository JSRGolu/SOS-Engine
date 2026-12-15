#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace sos {
/// Immutable decoded 32-bit float PCM audio buffer (mono or interleaved stereo).
/// Shareable safely across any number of simultaneous voices and cached in AssetCache.
struct AudioClip {
    std::uint32_t sampleRate = 48000;
    std::uint16_t channels = 1; // 1 = mono (best for 3D spatialization), 2 = interleaved stereo
    std::vector<float> samples; // frameCount * channels normalized to [-1, 1]
    std::string sourcePath;     // Optional UTF-8 path set by AudioLoader / ProjectWorkspace

    std::size_t frameCount() const { return channels ? samples.size() / channels : 0; }
    double durationSeconds() const {
        return sampleRate > 0 ? double(frameCount()) / double(sampleRate) : 0.;
    }
    bool valid() const {
        return sampleRate > 0 && (channels == 1 || channels == 2) && frameCount() > 0;
    }
};
using AudioClipPtr = std::shared_ptr<const AudioClip>;
} // namespace sos
