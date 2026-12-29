#pragma once
#include "audio/AudioTypes.hpp"
#include "core/Math.hpp"
#include <cstdint>
#include <string>
namespace sos {
/// Attachable 2D or 3D positional audio emitter on any Entity.
/// Follows the entity's WorldTransform (including parent hierarchies and animated bones)
/// and automatically computes velocity for Doppler shift via miniaudio.
struct AudioSourceComponent {
    std::string clipPath; // Project-relative UTF-8 path (WAV/MP3/FLAC/OGG)
    AudioBus bus = AudioBus::Sfx;
    float volume = 1.f;
    float pitch = 1.f;
    bool loop = false;
    bool playOnStart = false;
    bool spatial = true;
    float minDistance = 2.f;
    float maxDistance = 36.f;
    float rolloff = 1.f;
    AttenuationModel attenuation = AttenuationModel::InverseClamped;
    float dopplerFactor = 0.f;
    float reverbSend = 0.25f; // Serialized send level (DSP reverb bus not yet implemented)
    float lowPassCutoff = 0.f; // 0 = bypassed; e.g. 800 Hz for muffled/occluded audio (ma_lpf_node)
    float fadeInSec = 0.005f;

    // Runtime playback triggers (processed cleanly by SceneAudio::sync)
    void play() {
        wantPlay = true;
        wantStop = false;
        paused = false;
    }
    void stop(float fadeOut = 0.01f) {
        wantStop = true;
        wantPlay = false;
        stopFadeSec = fadeOut;
    }
    void pause() { paused = true; }
    void resume() { paused = false; }
    bool isPlaying() const { return activeHandle != 0 && !paused && !wantStop; }
    void resetPlaybackState() {
        activeHandle = 0;
        startedOnSpawn = false;
        wantPlay = false;
        wantStop = false;
        paused = false;
        lastPaused = false;
        hasPrevPos = false;
    }

    // Internal sync state managed by SceneAudio
    std::uint64_t activeHandle = 0;
    bool startedOnSpawn = false;
    bool wantPlay = false;
    bool wantStop = false;
    bool paused = false;
    bool lastPaused = false;
    float stopFadeSec = 0.01f;
    bool hasPrevPos = false;
    Vec3 prevWorldPos{};
};
} // namespace sos
