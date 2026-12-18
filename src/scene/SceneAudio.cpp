#include "scene/SceneAudio.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <unordered_set>
namespace sos {
void SceneAudio::attach(AudioMixer *mixer) {
    mixer_ = mixer;
    if (!mixer_)
        return;
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        mixer_->setBusVolume(AudioBus(i), busVols_[i]);
        mixer_->setBusMuted(AudioBus(i), busMuted_[i]);
    }
    mixer_->setReverb(reverb_);

    if (hasPendingMusic_ && pendingMusicClip_) {
        VoiceParams vp;
        vp.bus = AudioBus::Music;
        vp.volume = pendingMusicVol_;
        vp.loop = true;
        vp.spatial = false;
        vp.reverbSend = 0.f;
        vp.fadeInSec = std::max(0.01f, pendingMusicFade_);
        vp.isMusic = true;
        musicHandle_ = mixer_->play(pendingMusicClip_, vp);
        pendingMusicClip_.reset();
        hasPendingMusic_ = false;
    }

    for (auto &p : pendingOneShots_)
        mixer_->play(std::move(p.clip), p.params);
    pendingOneShots_.clear();
}

void SceneAudio::detach(float fadeOutSec) {
    if (mixer_) {
        mixer_->stopAll(fadeOutSec, false);
        mixer_->collectRetired();
    }
    mixer_ = nullptr;
    musicHandle_ = 0;
    entityVoices_.clear();
    hasPrevListener_ = false;
}

std::uint64_t SceneAudio::playOneShot(AudioClipPtr clip, float volume, float pitch, AudioBus bus) {
    if (!clip || !clip->valid())
        return 0;
    VoiceParams vp;
    vp.bus = bus;
    vp.volume = volume;
    vp.pitch = pitch;
    vp.spatial = false;
    vp.reverbSend = (bus == AudioBus::Ui || bus == AudioBus::Music) ? 0.f : 0.15f;
    if (mixer_)
        return mixer_->play(std::move(clip), vp);
    pendingOneShots_.push_back({std::move(clip), vp});
    return 0;
}

std::uint64_t SceneAudio::playAt(AudioClipPtr clip, Vec3 worldPos, float volume, float pitch,
                                 float minDist, float maxDist, float reverbSend) {
    if (!clip || !clip->valid())
        return 0;
    VoiceParams vp;
    vp.bus = AudioBus::Sfx;
    vp.volume = volume;
    vp.pitch = pitch;
    vp.spatial = true;
    vp.position = worldPos;
    vp.minDistance = minDist;
    vp.maxDistance = maxDist;
    vp.reverbSend = reverbSend;
    if (mixer_)
        return mixer_->play(std::move(clip), vp);
    pendingOneShots_.push_back({std::move(clip), vp});
    return 0;
}

void SceneAudio::playMusic(AudioClipPtr clip, float volume, float fadeSeconds) {
    if (!clip || !clip->valid())
        return;
    pendingMusicVol_ = std::clamp(volume, 0.f, 2.f);
    if (mixer_) {
        if (musicHandle_)
            mixer_->stopVoice(musicHandle_, std::max(0.01f, fadeSeconds));
        VoiceParams vp;
        vp.bus = AudioBus::Music;
        vp.volume = volume;
        vp.loop = true;
        vp.spatial = false;
        vp.reverbSend = 0.f;
        vp.fadeInSec = std::max(0.01f, fadeSeconds);
        vp.isMusic = true;
        musicHandle_ = mixer_->play(std::move(clip), vp);
        hasPendingMusic_ = false;
        pendingMusicClip_.reset();
    } else {
        pendingMusicClip_ = std::move(clip);
        pendingMusicVol_ = volume;
        pendingMusicFade_ = fadeSeconds;
        hasPendingMusic_ = true;
    }
}

void SceneAudio::stopMusic(float fadeSeconds) {
    hasPendingMusic_ = false;
    pendingMusicClip_.reset();
    if (mixer_ && musicHandle_) {
        mixer_->stopVoice(musicHandle_, std::max(0.01f, fadeSeconds));
        musicHandle_ = 0;
    }
}

void SceneAudio::setMusicVolume(float volume) {
    pendingMusicVol_ = std::clamp(volume, 0.f, 2.f);
    if (mixer_ && musicHandle_) {
        VoiceParams vp;
        vp.bus = AudioBus::Music;
        vp.volume = pendingMusicVol_;
        vp.loop = true;
        vp.spatial = false;
        vp.reverbSend = 0.f;
        vp.isMusic = true;
        mixer_->updateVoice(musicHandle_, vp);
    }
}

void SceneAudio::setBusVolume(AudioBus bus, float volume) {
    float v = std::clamp(volume, 0.f, 2.f);
    busVols_[std::size_t(bus)] = v;
    if (mixer_)
        mixer_->setBusVolume(bus, v);
}

void SceneAudio::setBusMuted(AudioBus bus, bool muted) {
    busMuted_[std::size_t(bus)] = muted;
    if (mixer_)
        mixer_->setBusMuted(bus, muted);
}

void SceneAudio::setReverb(ReverbPreset preset) {
    reverb_ = preset;
    if (mixer_)
        mixer_->setReverb(preset);
}

void SceneAudio::stopAll(float fadeOutSec, bool includeUi) {
    pendingOneShots_.clear();
    hasPendingMusic_ = false;
    pendingMusicClip_.reset();
    musicHandle_ = 0;
    entityVoices_.clear();
    if (mixer_)
        mixer_->stopAll(fadeOutSec, includeUi);
}

void SceneAudio::sync(Scene &scene, double dt, bool allowPlayOnStart,
                      const Camera *listenerOverride) {
    if (!mixer_)
        return;
    mixer_->collectRetired();

    // 1. Sync camera listener pose + velocity.
    const Camera &listenCam = listenerOverride ? *listenerOverride : scene.rig.camera;
    AudioListenerState ls;
    ls.position = listenCam.position;
    ls.forward = unit(listenCam.forward());
    ls.right = unit(listenCam.right());
    ls.up = unit(cross(ls.right, ls.forward));
    if (hasPrevListener_ && dt > 1e-5) {
        Vec3 rawVel = (ls.position - prevListenerPos_) * float(1.0 / dt);
        // Clamp extreme camera teleport spikes so Doppler never chirps on scene switches.
        if (length(rawVel) < 120.)
            ls.velocity = rawVel;
    }
    prevListenerPos_ = ls.position;
    hasPrevListener_ = true;
    mixer_->setListener(ls);

    // 2. Sync entity AudioSourceComponents (start/update/pause/stop + track live IDs).
    std::unordered_set<std::uint64_t> seenIds;
    seenIds.reserve(entityVoices_.size() + 16);

    for (auto &e : scene.entities()) {
        if (!e.active() || !e.has<AudioSourceComponent>())
            continue;
        auto &src = e.get<AudioSourceComponent>();
        seenIds.insert(e.uuid());

        Vec3 worldPos = scene.worldTransform(e, scene.interpolateTransforms).position;
        Vec3 vel{};
        if (const auto *rb = e.tryGet<RigidBodyComponent>()) {
            vel = rb->velocity;
        } else if (src.hasPrevPos && dt > 1e-5) {
            Vec3 rawVel = (worldPos - src.prevWorldPos) * float(1.0 / dt);
            if (length(rawVel) < 150.f)
                vel = rawVel;
        }
        src.prevWorldPos = worldPos;
        src.hasPrevPos = true;

        auto makeParams = [&]() {
            VoiceParams vp;
            vp.bus = src.bus;
            vp.volume = src.volume;
            vp.pitch = src.pitch;
            vp.loop = src.loop;
            vp.spatial = src.spatial;
            vp.position = worldPos;
            vp.velocity = vel;
            vp.minDistance = src.minDistance;
            vp.maxDistance = src.maxDistance;
            vp.rolloff = src.rolloff;
            vp.attenuation = src.attenuation;
            vp.dopplerFactor = src.dopplerFactor;
            vp.reverbSend = src.reverbSend;
            vp.lowPassCutoff = src.lowPassCutoff;
            vp.fadeInSec = src.fadeInSec;
            vp.isMusic = (src.bus == AudioBus::Music);
            return vp;
        };

        if (allowPlayOnStart && src.playOnStart && !src.startedOnSpawn) {
            src.startedOnSpawn = true;
            src.wantPlay = true;
        }

        if (src.wantStop) {
            src.wantStop = false;
            if (src.activeHandle) {
                mixer_->stopVoice(src.activeHandle, src.stopFadeSec);
                src.activeHandle = 0;
                entityVoices_.erase(e.uuid());
            }
        }

        if (src.wantPlay) {
            src.wantPlay = false;
            if (src.activeHandle)
                mixer_->stopVoice(src.activeHandle, 0.006f);
            if (src.clip && src.clip->valid()) {
                src.activeHandle = mixer_->play(src.clip, makeParams());
                src.lastPaused = false;
                if (src.activeHandle)
                    entityVoices_[e.uuid()] = src.activeHandle;
            } else {
                src.activeHandle = 0;
                entityVoices_.erase(e.uuid());
            }
        } else if (src.activeHandle) {
            if (src.paused != src.lastPaused) {
                mixer_->setVoicePaused(src.activeHandle, src.paused);
                src.lastPaused = src.paused;
            }
            mixer_->updateVoice(src.activeHandle, makeParams());
        }
    }

    // 3. Automatically fade out & stop voices belonging to destroyed or removed entities.
    for (auto it = entityVoices_.begin(); it != entityVoices_.end();) {
        if (!seenIds.contains(it->first)) {
            mixer_->stopVoice(it->second, 0.012f);
            it = entityVoices_.erase(it);
        } else {
            ++it;
        }
    }
}
} // namespace sos
