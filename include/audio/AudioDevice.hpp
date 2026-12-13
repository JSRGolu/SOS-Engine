#pragma once
#include "audio/AudioMixer.hpp"
#include <cstdint>
#include <memory>
namespace sos {
/// Thin native OS PCM output wrapper owning one AudioMixer.
/// Pulls 48 kHz stereo float32 buffers directly from AudioMixer::renderFrames() on the OS
/// real-time audio thread (macOS CoreAudio AudioUnit, Windows WASAPI, Linux ALSA/null fallback).
class AudioDevice {
    struct Impl;
    AudioMixer mixer_;
    std::unique_ptr<Impl> impl_;
    bool outputOpen_ = false;

  public:
    explicit AudioDevice(bool openOutput = true,
                         std::uint32_t sampleRate = AudioMixer::defaultSampleRate);
    ~AudioDevice();
    AudioDevice(const AudioDevice &) = delete;
    AudioDevice &operator=(const AudioDevice &) = delete;

    AudioMixer &mixer() { return mixer_; }
    const AudioMixer &mixer() const { return mixer_; }
    bool isOutputOpen() const { return outputOpen_; }
    std::uint32_t sampleRate() const { return mixer_.sampleRate(); }
};
} // namespace sos
