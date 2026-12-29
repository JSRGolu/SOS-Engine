#pragma once
#include "audio/AudioTypes.hpp"
#include "core/Math.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sos {
class Camera;
class Scene;

/// High-level scene audio controller owned by Scene (`scene.audio`).
/// Buffers commands issued during Scene::build() so playback and bus settings
/// apply immediately once GameHost / EditorApp / test attaches an IAudioBackend.
class SceneAudio {
    struct PendingPlay {
        std::string path;
        Vec3 pos{};
        float volume = 1.f;
        float pitch = 1.f;
        float minDist = 2.f;
        float maxDist = 36.f;
        AudioBus bus = AudioBus::Sfx;
        bool spatial = false;
    };
    IAudioBackend *engine_ = nullptr;
    ReverbPreset reverb_ = ReverbPreset::None;
    std::array<float, audioBusCount> busVols_{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> busMuted_{false, false, false, false, false};

    std::string pendingMusicPath_;
    float pendingMusicVol_ = 0.7f;
    float pendingMusicFade_ = 0.5f;
    bool hasPendingMusic_ = false;
    bool musicPlaying_ = false;

    std::string assetRoot_;
    std::vector<PendingPlay> pendingOneShots_;

    std::string resolveClipPath(std::string_view path) const;

  public:
    void attach(IAudioBackend *engine);
    void detach(float fadeOutSec = 0.015f);
    IAudioBackend *engine() const { return engine_; }

    void setAssetRoot(std::string_view root);
    std::string assetRoot() const { return assetRoot_; }

    std::uint64_t playOneShot(std::string_view path, float volume = 1.f, float pitch = 1.f,
                              AudioBus bus = AudioBus::Sfx);

    std::uint64_t playAt(std::string_view path, Vec3 worldPos, float volume = 1.f, float pitch = 1.f,
                         float minDist = 2.f, float maxDist = 36.f,
                         AudioBus bus = AudioBus::Sfx);

    void playMusic(std::string_view path, float volume = 0.7f, float fadeSeconds = 0.8f);
    void stopMusic(float fadeSeconds = 0.5f);
    bool isMusicPlaying() const { return musicPlaying_ || hasPendingMusic_; }
    float musicVolume() const { return pendingMusicVol_; }
    void setMusicVolume(float volume);

    void setMasterVolume(float volume) { setBusVolume(AudioBus::Master, volume); }
    void setBusVolume(AudioBus bus, float volume);
    void setBusMuted(AudioBus bus, bool muted);
    float busVolume(AudioBus bus) const { return busVols_[std::size_t(bus)]; }
    bool busMuted(AudioBus bus) const { return busMuted_[std::size_t(bus)]; }

    /// Stores the scene reverb preset (persisted in SettingsCodec; DSP reverb is not yet implemented in AudioEngine).
    void setReverb(ReverbPreset preset);
    ReverbPreset reverb() const { return reverb_; }

    void stopAll(float fadeOutSec = 0.015f, bool includeUi = false);

    void sync(Scene &scene, double dt, bool allowPlayOnStart = true,
              const Camera *listenerOverride = nullptr);
};
} // namespace sos
