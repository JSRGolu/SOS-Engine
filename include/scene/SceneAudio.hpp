#pragma once
#include "audio/AudioClip.hpp"
#include "audio/AudioDsp.hpp"
#include "audio/AudioMixer.hpp"
#include "core/Math.hpp"
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>
namespace sos {
class Camera;
class Scene;

/// High-level scene audio controller owned by Scene (`scene.audio`).
/// Buffers commands issued during Scene::build() so playback, bus settings, and reverb presets
/// apply immediately once GameHost (or a headless test) attaches an AudioMixer.
class SceneAudio {
    struct PendingPlay {
        AudioClipPtr clip;
        VoiceParams params;
    };
    AudioMixer *mixer_ = nullptr;
    ReverbPreset reverb_ = ReverbPreset::None;
    std::array<float, audioBusCount> busVols_{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> busMuted_{false, false, false, false, false};

    std::uint64_t musicHandle_ = 0;
    AudioClipPtr pendingMusicClip_;
    float pendingMusicVol_ = 0.7f;
    float pendingMusicFade_ = 0.5f;
    bool hasPendingMusic_ = false;

    std::vector<PendingPlay> pendingOneShots_;
    std::unordered_map<std::uint64_t, std::uint64_t> entityVoices_;
    bool hasPrevListener_ = false;
    Vec3 prevListenerPos_{};

  public:
    /// Connects this SceneAudio to a live or offline AudioMixer and flushes queued settings/plays.
    void attach(AudioMixer *mixer);
    void detach(float fadeOutSec = 0.015f);
    AudioMixer *mixer() const { return mixer_; }

    /// Fire-and-forget 2D sound (UI, notifications, 2D SFX).
    std::uint64_t playOneShot(AudioClipPtr clip, float volume = 1.f, float pitch = 1.f,
                              AudioBus bus = AudioBus::Sfx);

    /// Fire-and-forget 3D sound at a fixed world position (survives entity destruction).
    std::uint64_t playAt(AudioClipPtr clip, Vec3 worldPos, float volume = 1.f, float pitch = 1.f,
                         float minDist = 2.f, float maxDist = 36.f, float reverbSend = 0.3f);

    /// Loops a 2D background music track with smooth equal-power cross-fade from the previous track.
    void playMusic(AudioClipPtr clip, float volume = 0.7f, float fadeSeconds = 0.8f);
    void stopMusic(float fadeSeconds = 0.5f);
    bool isMusicPlaying() const { return musicHandle_ != 0 || hasPendingMusic_; }
    float musicVolume() const { return pendingMusicVol_; }
    void setMusicVolume(float volume);

    void setMasterVolume(float volume) { setBusVolume(AudioBus::Master, volume); }
    void setBusVolume(AudioBus bus, float volume);
    void setBusMuted(AudioBus bus, bool muted);
    float busVolume(AudioBus bus) const { return busVols_[std::size_t(bus)]; }
    bool busMuted(AudioBus bus) const { return busMuted_[std::size_t(bus)]; }

    void setReverb(ReverbPreset preset);
    ReverbPreset reverb() const { return reverb_; }

    void stopAll(float fadeOutSec = 0.015f, bool includeUi = false);

    /// Syncs camera listener pose, entity AudioSourceComponents (including destroyed cleanup),
    /// and retires finished AudioClip references on the main thread.
    void sync(Scene &scene, double dt, bool allowPlayOnStart = true,
              const Camera *listenerOverride = nullptr);
};
} // namespace sos
