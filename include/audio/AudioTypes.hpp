#pragma once
#include "core/Math.hpp"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sos {

class Scene;

enum class AudioBus : std::uint8_t { Master = 0, Sfx = 1, Music = 2, Ambience = 3, Ui = 4 };
inline constexpr std::size_t audioBusCount = 5;

enum class ReverbPreset : std::uint8_t { None = 0, Room, Hall, Cave, Outdoor };
enum class AttenuationModel : std::uint8_t { None = 0, Inverse, InverseClamped, Linear };

struct AudioTelemetry {
    unsigned activeVoices = 0;
    float peakDb = -96.f;
    bool deviceOpen = false;
};

/// Abstract audio backend interface implemented by AudioEngine (miniaudio) in SosEngineLib,
/// keeping SosCore decoupled from miniaudio.
class IAudioBackend {
  public:
    virtual ~IAudioBackend() = default;
    virtual std::uint64_t playOneShot(std::string_view path, float volume = 1.f, float pitch = 1.f,
                                      AudioBus bus = AudioBus::Sfx) = 0;
    virtual std::uint64_t playAt(std::string_view path, const Vec3 &pos, float volume = 1.f,
                                 float pitch = 1.f, float minDist = 2.f, float maxDist = 36.f,
                                 AudioBus bus = AudioBus::Sfx) = 0;
    virtual void playMusic(std::string_view path, float volume = 0.7f, float fadeSec = 0.8f) = 0;
    virtual void stopMusic(float fadeSec = 0.5f) = 0;
    virtual void setMusicVolume(float volume) = 0;
    virtual void setBusVolume(AudioBus bus, float volume) = 0;
    virtual void setBusMuted(AudioBus bus, bool muted) = 0;
    virtual void stopAll(float fadeOutSec = 0.015f, bool includeUi = false) = 0;
    virtual void setAssetRoot(std::string_view) {}
    virtual void sync(Scene &scene, double dt, bool allowPlayOnStart, const Vec3 &listenerPos,
                      const Vec3 &listenerFwd, const Vec3 &listenerUp) = 0;
};

} // namespace sos
