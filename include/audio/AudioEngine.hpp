#pragma once
#include "audio/AudioTypes.hpp"
#include "core/Math.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace sos {

class Scene;

/// Cross-platform audio engine backed by miniaudio (WAV/MP3/FLAC/OGG, 3D spatialization,
/// Doppler, 5 mix bus groups, and noDevice headless mode for tests & --smoke-test).
class AudioEngine final : public IAudioBackend {
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    explicit AudioEngine(bool openDevice = true);
    ~AudioEngine() override;
    AudioEngine(const AudioEngine &) = delete;
    AudioEngine &operator=(const AudioEngine &) = delete;

    bool init(bool headless = false);
    void shutdown();
    bool isDeviceOpen() const;

    void setAssetRoot(std::string_view root) override;
    std::string assetRoot() const;

    std::uint64_t playOneShot(std::string_view path, float volume = 1.f, float pitch = 1.f,
                              AudioBus bus = AudioBus::Sfx) override;

    std::uint64_t playAt(std::string_view path, const Vec3 &pos, float volume = 1.f,
                         float pitch = 1.f, float minDist = 2.f, float maxDist = 36.f,
                         AudioBus bus = AudioBus::Sfx) override;

    void playMusic(std::string_view path, float volume = 0.7f, float fadeSec = 0.8f) override;
    void stopMusic(float fadeSec = 0.5f) override;
    void setMusicVolume(float volume) override;

    void setBusVolume(AudioBus bus, float volume) override;
    void setBusMuted(AudioBus bus, bool muted) override;
    float busVolume(AudioBus bus) const;
    bool busMuted(AudioBus bus) const;

    void stopHandle(std::uint64_t handle, float fadeOutSec = 0.015f);
    void stopAll(float fadeOutSec = 0.015f, bool includeUi = false) override;

    void sync(Scene &scene, double dt, bool allowPlayOnStart, const Vec3 &listenerPos,
              const Vec3 &listenerFwd, const Vec3 &listenerUp) override;

    AudioTelemetry telemetry() const;
};

} // namespace sos
