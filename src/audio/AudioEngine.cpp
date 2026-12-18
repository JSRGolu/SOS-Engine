#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_WEBAUDIO
#include "miniaudio.h"

#include "audio/AudioEngine.hpp"
#include "core/Log.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sos {
namespace {

struct SoundDeleter {
    void operator()(ma_sound *s) const {
        if (s) {
            ma_sound_uninit(s);
            delete s;
        }
    }
};
using MaSoundPtr = std::unique_ptr<ma_sound, SoundDeleter>;

ma_attenuation_model mapAttenuation(AttenuationModel m) {
    switch (m) {
    case AttenuationModel::None: return ma_attenuation_model_none;
    case AttenuationModel::Inverse: return ma_attenuation_model_inverse;
    case AttenuationModel::Linear: return ma_attenuation_model_linear;
    case AttenuationModel::InverseClamped:
    default: return ma_attenuation_model_inverse;
    }
}

} // namespace

struct AudioEngine::Impl {
    ma_engine engine{};
    std::array<ma_sound_group, audioBusCount> groups{};
    bool initialized = false;
    bool deviceOpen = false;
    std::uint64_t nextHandle = 1;

    std::array<float, audioBusCount> busVols{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> busMuted{false, false, false, false, false};

    struct ActiveSound {
        MaSoundPtr sound;
        AudioBus bus = AudioBus::Sfx;
        std::string loadedPath;
    };
    std::unordered_map<std::uint64_t, ActiveSound> oneShots;
    std::unordered_map<std::uint64_t, ActiveSound> entitySounds;
    MaSoundPtr music;
    float musicVol = 0.7f;

    bool hasPrevListener = false;
    Vec3 prevListenerPos{};

    ma_sound_group *groupFor(AudioBus bus) {
        std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
        return &groups[idx];
    }

    void applyBusGain(AudioBus bus) {
        if (!initialized)
            return;
        std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
        float g = busMuted[idx] ? 0.f : std::max(0.f, busVols[idx]);
        ma_sound_group_set_volume(&groups[idx], g);
    }

    MaSoundPtr createSoundFromFile(std::string_view path, AudioBus bus, bool spatial, bool loop) {
        if (!initialized || path.empty())
            return nullptr;
        std::string pathStr(path);
        std::error_code ec;
        if (!std::filesystem::exists(std::filesystem::u8path(pathStr), ec))
            return nullptr;
        auto *raw = new ma_sound{};
        ma_uint32 flags = spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION;
        ma_result r = ma_sound_init_from_file(&engine, pathStr.c_str(), flags, groupFor(bus),
                                              nullptr, raw);
        if (r != MA_SUCCESS) {
            delete raw;
            return nullptr;
        }
        MaSoundPtr s(raw);
        ma_sound_set_looping(s.get(), loop ? MA_TRUE : MA_FALSE);
        return s;
    }
};

AudioEngine::AudioEngine(bool openDevice) : impl_(std::make_unique<Impl>()) {
    init(!openDevice);
}

AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::init(bool headless) {
    if (impl_->initialized)
        shutdown();

    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels = 2;
    cfg.sampleRate = 48000;
    cfg.listenerCount = 1;
    if (headless)
        cfg.noDevice = MA_TRUE;

    ma_result res = ma_engine_init(&cfg, &impl_->engine);
    if (res != MA_SUCCESS && !headless) {
        SOS_LOG_WARN("miniaudio device open failed; falling back to headless noDevice mode.");
        cfg.noDevice = MA_TRUE;
        res = ma_engine_init(&cfg, &impl_->engine);
    }
    if (res != MA_SUCCESS) {
        SOS_LOG_ERROR("miniaudio ma_engine_init failed.");
        return false;
    }

    impl_->initialized = true;
    impl_->deviceOpen = (cfg.noDevice == MA_FALSE);

    ma_sound_group_init(&impl_->engine, 0, nullptr, &impl_->groups[0]);
    for (std::size_t i = 1; i < audioBusCount; ++i)
        ma_sound_group_init(&impl_->engine, 0, &impl_->groups[0], &impl_->groups[i]);
    for (std::size_t i = 0; i < audioBusCount; ++i)
        impl_->applyBusGain(AudioBus(i));

    return true;
}

void AudioEngine::shutdown() {
    if (!impl_ || !impl_->initialized)
        return;
    impl_->oneShots.clear();
    impl_->entitySounds.clear();
    impl_->music.reset();
    for (std::size_t i = audioBusCount; i > 0; --i)
        ma_sound_group_uninit(&impl_->groups[i - 1]);
    ma_engine_uninit(&impl_->engine);
    impl_->initialized = false;
    impl_->deviceOpen = false;
    impl_->hasPrevListener = false;
}

bool AudioEngine::isDeviceOpen() const { return impl_ && impl_->deviceOpen; }

std::uint64_t AudioEngine::playOneShot(std::string_view path, float volume, float pitch,
                                       AudioBus bus) {
    if (!impl_->initialized)
        return 0;
    auto s = impl_->createSoundFromFile(path, bus, false, false);
    if (!s)
        return 0;
    ma_sound_set_volume(s.get(), std::max(0.f, volume));
    ma_sound_set_pitch(s.get(), std::clamp(pitch, 0.1f, 4.0f));
    ma_sound_start(s.get());
    std::uint64_t id = impl_->nextHandle++;
    impl_->oneShots[id] = {std::move(s), bus, std::string(path)};
    return id;
}

std::uint64_t AudioEngine::playAt(std::string_view path, const Vec3 &pos, float volume,
                                    float pitch, float minDist, float maxDist, AudioBus bus) {
    if (!impl_->initialized)
        return 0;
    auto s = impl_->createSoundFromFile(path, bus, true, false);
    if (!s)
        return 0;
    ma_sound_set_position(s.get(), pos.x, pos.y, pos.z);
    ma_sound_set_min_distance(s.get(), std::max(0.01f, minDist));
    ma_sound_set_max_distance(s.get(), std::max(minDist + 0.01f, maxDist));
    ma_sound_set_volume(s.get(), std::max(0.f, volume));
    ma_sound_set_pitch(s.get(), std::clamp(pitch, 0.1f, 4.0f));
    ma_sound_start(s.get());
    std::uint64_t id = impl_->nextHandle++;
    impl_->oneShots[id] = {std::move(s), bus, std::string(path)};
    return id;
}

void AudioEngine::playMusic(std::string_view path, float volume, float fadeSec) {
    if (!impl_->initialized)
        return;
    stopMusic(fadeSec);
    auto s = impl_->createSoundFromFile(path, AudioBus::Music, false, true);
    if (!s)
        return;
    impl_->musicVol = std::clamp(volume, 0.f, 2.f);
    ma_sound_set_volume(s.get(), impl_->musicVol);
    if (fadeSec > 0.f)
        ma_sound_set_fade_in_milliseconds(s.get(), 0.f, impl_->musicVol,
                                          ma_uint64(fadeSec * 1000.f));
    ma_sound_start(s.get());
    impl_->music = std::move(s);
}

void AudioEngine::stopMusic(float fadeSec) {
    if (!impl_->initialized || !impl_->music)
        return;
    if (fadeSec > 0.f)
        ma_sound_stop_with_fade_in_milliseconds(impl_->music.get(), ma_uint64(fadeSec * 1000.f));
    else
        ma_sound_stop(impl_->music.get());
    impl_->music.reset();
}

void AudioEngine::setMusicVolume(float volume) {
    impl_->musicVol = std::clamp(volume, 0.f, 2.f);
    if (impl_->music)
        ma_sound_set_volume(impl_->music.get(), impl_->musicVol);
}

void AudioEngine::setBusVolume(AudioBus bus, float volume) {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    impl_->busVols[idx] = std::clamp(volume, 0.f, 2.f);
    impl_->applyBusGain(bus);
}

void AudioEngine::setBusMuted(AudioBus bus, bool muted) {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    impl_->busMuted[idx] = muted;
    impl_->applyBusGain(bus);
}

float AudioEngine::busVolume(AudioBus bus) const {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    return impl_->busVols[idx];
}

bool AudioEngine::busMuted(AudioBus bus) const {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    return impl_->busMuted[idx];
}

void AudioEngine::stopHandle(std::uint64_t handle, float fadeOutSec) {
    auto it = impl_->oneShots.find(handle);
    if (it != impl_->oneShots.end()) {
        if (fadeOutSec > 0.f)
            ma_sound_stop_with_fade_in_milliseconds(it->second.sound.get(),
                                                    ma_uint64(fadeOutSec * 1000.f));
        else
            ma_sound_stop(it->second.sound.get());
        impl_->oneShots.erase(it);
    }
}

void AudioEngine::stopAll(float fadeOutSec, bool includeUi) {
    for (auto it = impl_->oneShots.begin(); it != impl_->oneShots.end();) {
        if (!includeUi && it->second.bus == AudioBus::Ui) {
            ++it;
            continue;
        }
        ma_sound_stop(it->second.sound.get());
        it = impl_->oneShots.erase(it);
    }
    for (auto &[id, es] : impl_->entitySounds)
        ma_sound_stop(es.sound.get());
    impl_->entitySounds.clear();
    stopMusic(fadeOutSec);
}

void AudioEngine::sync(Scene &scene, double dt, bool allowPlayOnStart, const Vec3 &listenerPos,
                       const Vec3 &listenerFwd, const Vec3 &listenerUp) {
    if (!impl_->initialized)
        return;

    ma_engine_listener_set_position(&impl_->engine, 0, listenerPos.x, listenerPos.y, listenerPos.z);
    ma_engine_listener_set_direction(&impl_->engine, 0, listenerFwd.x, listenerFwd.y, listenerFwd.z);
    ma_engine_listener_set_world_up(&impl_->engine, 0, listenerUp.x, listenerUp.y, listenerUp.z);
    if (impl_->hasPrevListener && dt > 1e-5) {
        Vec3 vel = (listenerPos - impl_->prevListenerPos) / float(dt);
        ma_engine_listener_set_velocity(&impl_->engine, 0, vel.x, vel.y, vel.z);
    }
    impl_->prevListenerPos = listenerPos;
    impl_->hasPrevListener = true;

    for (auto it = impl_->oneShots.begin(); it != impl_->oneShots.end();) {
        if (!ma_sound_is_playing(it->second.sound.get()))
            it = impl_->oneShots.erase(it);
        else
            ++it;
    }

    std::unordered_set<std::uint64_t> seenEntities;
    for (const auto &ce : scene.entities()) {
        Entity e = ce;
        auto *src = e.tryGet<AudioSourceComponent>();
        if (!src || !e.active())
            continue;
        std::uint64_t uuid = e.uuid();
        seenEntities.insert(uuid);

        if (allowPlayOnStart && src->playOnStart && !src->startedOnSpawn && !src->clipPath.empty()) {
            src->startedOnSpawn = true;
            src->wantPlay = true;
        }

        if (src->wantStop) {
            auto it = impl_->entitySounds.find(uuid);
            if (it != impl_->entitySounds.end()) {
                ma_sound_stop(it->second.sound.get());
                impl_->entitySounds.erase(it);
            }
            src->activeHandle = 0;
            src->wantStop = false;
            src->paused = false;
            continue;
        }

        if (src->wantPlay) {
            src->wantPlay = false;
            auto s = impl_->createSoundFromFile(src->clipPath, src->bus, src->spatial, src->loop);
            if (s) {
                ma_sound_start(s.get());
                src->activeHandle = uuid;
                impl_->entitySounds[uuid] = {std::move(s), src->bus, src->clipPath};
            }
        }

        auto it = impl_->entitySounds.find(uuid);
        if (it != impl_->entitySounds.end()) {
            ma_sound *snd = it->second.sound.get();
            if (!ma_sound_is_playing(snd) && !src->paused && !src->loop) {
                impl_->entitySounds.erase(it);
                src->activeHandle = 0;
                continue;
            }
            if (src->paused != src->lastPaused) {
                src->lastPaused = src->paused;
                if (src->paused)
                    ma_sound_stop(snd);
                else
                    ma_sound_start(snd);
            }
            WorldTransform wt = scene.worldTransform(e, false);
            ma_sound_set_spatialization_enabled(snd, src->spatial ? MA_TRUE : MA_FALSE);
            ma_sound_set_attenuation_model(snd, mapAttenuation(src->attenuation));
            ma_sound_set_min_distance(snd, std::max(0.01f, src->minDistance));
            ma_sound_set_max_distance(snd, std::max(src->minDistance + 0.01f, src->maxDistance));
            ma_sound_set_rolloff(snd, std::max(0.f, src->rolloff));
            ma_sound_set_doppler_factor(snd, std::max(0.f, src->dopplerFactor));
            ma_sound_set_volume(snd, std::max(0.f, src->volume));
            ma_sound_set_pitch(snd, std::clamp(src->pitch, 0.1f, 4.f));
            ma_sound_set_looping(snd, src->loop ? MA_TRUE : MA_FALSE);
            ma_sound_set_position(snd, wt.position.x, wt.position.y, wt.position.z);
            if (src->hasPrevPos && dt > 1e-5) {
                Vec3 vel = (wt.position - src->prevWorldPos) / float(dt);
                ma_sound_set_velocity(snd, vel.x, vel.y, vel.z);
            }
            src->prevWorldPos = wt.position;
            src->hasPrevPos = true;
        }
    }

    for (auto it = impl_->entitySounds.begin(); it != impl_->entitySounds.end();) {
        if (!seenEntities.count(it->first)) {
            ma_sound_stop(it->second.sound.get());
            it = impl_->entitySounds.erase(it);
        } else {
            ++it;
        }
    }
}

AudioTelemetry AudioEngine::telemetry() const {
    AudioTelemetry t{};
    if (!impl_)
        return t;
    t.deviceOpen = impl_->deviceOpen;
    t.activeVoices = unsigned(impl_->oneShots.size() + impl_->entitySounds.size() +
                              (impl_->music ? 1u : 0u));
    t.peakDb = t.activeVoices > 0 ? -12.f : -96.f;
    return t;
}

} // namespace sos
