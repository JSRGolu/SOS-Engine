#pragma once
#include "audio/AudioClip.hpp"
#include <cstdint>
#include <span>
namespace sos {
enum class WaveShape { Sine, Triangle, Saw, Square, WhiteNoise, PinkNoise };

/// Simple ADSR amplitude envelope (seconds, sustain in [0, 1]).
struct Envelope {
    float attack = 0.005f;
    float decay = 0.08f;
    float sustain = 0.7f;
    float release = 0.08f;
};

/// Built-in deterministic procedural sound synthesizer producing ready-to-play AudioClipPtrs
/// with zero external files (useful for prototyping, SFX, chimes, impacts, ambience and tests).
class SoundSynth {
  public:
    static constexpr std::uint32_t defaultRate = 48000;

    /// Pure tone or noise burst with ADSR envelope.
    static AudioClipPtr tone(float freqHz, float durationSec, WaveShape shape = WaveShape::Sine,
                             Envelope env = {}, float amplitude = 0.75f,
                             std::uint32_t sampleRate = defaultRate, std::uint64_t seed = 1);

    /// Continuous frequency sweep (e.g. lasers, jumps, impacts, Doppler test signals).
    static AudioClipPtr sweep(float startHz, float endHz, float durationSec,
                              WaveShape shape = WaveShape::Saw, Envelope env = {},
                              float amplitude = 0.75f, std::uint32_t sampleRate = defaultRate,
                              std::uint64_t seed = 1);

    /// Layered harmonic chime / bell (great for pickups, UI, and 3D beacons).
    static AudioClipPtr chime(std::span<const float> freqsHz, float durationSec,
                              float amplitude = 0.65f, std::uint32_t sampleRate = defaultRate);

    /// Punchy low-end impact / footstep / explosion combining sub-sweep + filtered noise burst.
    static AudioClipPtr impact(float baseHz = 110.f, float durationSec = 0.32f,
                               float noiseMix = 0.45f, float amplitude = 0.85f,
                               std::uint32_t sampleRate = defaultRate, std::uint64_t seed = 42);

    /// Seamless looping filtered pink-noise wind / atmospheric bed (stereo).
    static AudioClipPtr ambienceBed(float durationSec = 4.0f, float cutoffHz = 520.f,
                                    float droneHz = 110.f, float amplitude = 0.45f,
                                    std::uint32_t sampleRate = defaultRate,
                                    std::uint64_t seed = 7);
};
} // namespace sos
