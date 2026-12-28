#include "assets/AssetPaths.hpp"
#include "audio/AudioEngine.hpp"
#include "core/Log.hpp"
#include "core/Profile.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_WEBAUDIO
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef L
#undef C
#undef R

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace sos {
namespace {

constexpr std::size_t kMaxOneShots = 64;
constexpr float kMaxDopplerSpeed = 100.f;

struct SoundDeleter {
    void operator()(ma_sound *s) const {
        if (s) {
            ma_sound_uninit(s);
            delete s;
        }
    }
};
using MaSoundPtr = std::unique_ptr<ma_sound, SoundDeleter>;

struct LpfDeleter {
    void operator()(ma_lpf_node *n) const {
        if (n) {
            ma_lpf_node_uninit(n, nullptr);
            delete n;
        }
    }
};
using MaLpfPtr = std::unique_ptr<ma_lpf_node, LpfDeleter>;

ma_attenuation_model mapAttenuation(AttenuationModel m) {
    switch (m) {
    case AttenuationModel::None: return ma_attenuation_model_none;
    case AttenuationModel::Inverse: return ma_attenuation_model_inverse;
    case AttenuationModel::Linear: return ma_attenuation_model_linear;
    case AttenuationModel::InverseClamped:
    default: return ma_attenuation_model_inverse;
    }
}

Vec3 clampDopplerVelocity(Vec3 vel) {
    float spd = length(vel);
    if (spd > kMaxDopplerSpeed)
        vel *= (kMaxDopplerSpeed / spd);
    return vel;
}

} // namespace

struct AudioEngine::Impl {
    ma_engine engine{};
    std::array<ma_sound_group, audioBusCount> groups{};
    bool initialized = false;
    bool deviceOpen = false;
    std::uint64_t nextHandle = 1;
    std::string assetRoot;
    std::atomic<float> peakLinear{0.f};

    std::array<float, audioBusCount> busVols{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> busMuted{false, false, false, false, false};

    struct ActiveSound {
        MaLpfPtr lpf;      // Declared BEFORE sound so sound uninits first
        MaSoundPtr sound;
        AudioBus bus = AudioBus::Sfx;
        std::string loadedPath;
        double elapsedSec = 0.0;
        double lengthSec = 0.0;
        float appliedCutoff = 0.f;
    };
    struct FadingVoice {
        MaLpfPtr lpf;      // Declared BEFORE sound so sound uninits first
        MaSoundPtr sound;
        double remainingSec = 0.0;
    };
    std::unordered_map<std::uint64_t, ActiveSound> oneShots;
    std::unordered_map<std::uint64_t, ActiveSound> entitySounds;
    std::vector<FadingVoice> fadingOut;
    MaSoundPtr music;
    float musicVol = 0.7f;

    bool hasPrevListener = false;
    Vec3 prevListenerPos{};

    static void onAudioProcess(void *userData, float *framesOut, ma_uint64 frameCount) {
        auto *self = static_cast<Impl *>(userData);
        if (!self || !framesOut || frameCount == 0)
            return;
        const ma_uint32 ch = ma_engine_get_channels(&self->engine);
        const std::size_t total = std::size_t(frameCount) * std::size_t(ch);
        float blockPeak = 0.f;
        for (std::size_t i = 0; i < total; ++i) {
            float a = std::fabs(framesOut[i]);
            if (a > blockPeak)
                blockPeak = a;
        }
        if (blockPeak < 1e-5f)
            blockPeak = 0.f;
        self->peakLinear.store(blockPeak, std::memory_order_relaxed);
    }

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

    std::filesystem::path resolveClipPath(std::string_view path,
                                          std::string_view overrideRoot = {}) const {
        std::filesystem::path p = AssetPaths::utf8ToPath(path);
        if (p.is_absolute())
            return p;
        std::error_code ec;
        if (!overrideRoot.empty()) {
            std::filesystem::path candidate = AssetPaths::utf8ToPath(overrideRoot) / p;
            if (std::filesystem::exists(candidate, ec))
                return candidate;
        }
        if (!assetRoot.empty()) {
            std::filesystem::path candidate = AssetPaths::utf8ToPath(assetRoot) / p;
            if (std::filesystem::exists(candidate, ec))
                return candidate;
        }
        return p;
    }

    MaSoundPtr createSoundFromFile(std::string_view path, AudioBus bus, bool spatial, bool loop,
                                   bool stream = false, std::string_view overrideRoot = {}) {
        if (!initialized || path.empty())
            return nullptr;
        std::filesystem::path fsPath = resolveClipPath(path, overrideRoot);
        std::error_code ec;
        if (!std::filesystem::exists(fsPath, ec))
            return nullptr;
        auto *raw = new ma_sound{};
        ma_uint32 flags = spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION;
        if (stream)
            flags |= MA_SOUND_FLAG_STREAM;
#ifdef _WIN32
        ma_result r =
            ma_sound_init_from_file_w(&engine, fsPath.c_str(), flags, groupFor(bus), nullptr, raw);
#else
        std::string utf8 = AssetPaths::pathToUtf8(fsPath);
        ma_result r =
            ma_sound_init_from_file(&engine, utf8.c_str(), flags, groupFor(bus), nullptr, raw);
#endif
        if (r != MA_SUCCESS) {
            delete raw;
            return nullptr;
        }
        MaSoundPtr s(raw);
        ma_sound_set_looping(s.get(), loop ? MA_TRUE : MA_FALSE);
        return s;
    }

    void retireWithFade(MaSoundPtr s, MaLpfPtr lpf, float fadeSec) {
        if (!s)
            return;
        if (fadeSec > 0.f) {
            ma_sound_stop_with_fade_in_milliseconds(s.get(), ma_uint64(fadeSec * 1000.f));
            fadingOut.push_back({std::move(lpf), std::move(s), double(fadeSec) + 0.05});
        } else {
            ma_sound_stop(s.get());
        }
    }

    void enforceOneShotCap() {
        while (oneShots.size() >= kMaxOneShots) {
            auto oldest = std::min_element(
                oneShots.begin(), oneShots.end(),
                [](const auto &a, const auto &b) { return a.first < b.first; });
            if (oldest == oneShots.end())
                break;
            ma_sound_stop(oldest->second.sound.get());
            oneShots.erase(oldest);
        }
    }

    void updateEntityLpf(ActiveSound &es, float requestedCutoff) {
        if (!es.sound)
            return;
        ma_sound *snd = es.sound.get();
        const bool wantLpf = (requestedCutoff > 0.f && requestedCutoff < 18000.f);
        if (!wantLpf) {
            if (es.lpf) {
                ma_node_attach_output_bus(snd, 0, groupFor(es.bus), 0);
                es.lpf.reset();
                es.appliedCutoff = 0.f;
            }
            return;
        }
        const float clampedCutoff = std::clamp(requestedCutoff, 20.f, 18000.f);
        const ma_uint32 ch = ma_engine_get_channels(&engine);
        const ma_uint32 sr = ma_engine_get_sample_rate(&engine);
        if (!es.lpf) {
            auto *rawLpf = new ma_lpf_node{};
            ma_lpf_node_config cfg = ma_lpf_node_config_init(ch, sr, double(clampedCutoff), 2);
            if (ma_lpf_node_init(ma_engine_get_node_graph(&engine), &cfg, nullptr, rawLpf) !=
                MA_SUCCESS) {
                delete rawLpf;
                return;
            }
            es.lpf.reset(rawLpf);
            ma_node_attach_output_bus(es.lpf.get(), 0, groupFor(es.bus), 0);
            ma_node_attach_output_bus(snd, 0, es.lpf.get(), 0);
            es.appliedCutoff = clampedCutoff;
        } else if (std::fabs(es.appliedCutoff - clampedCutoff) > 1.f) {
            ma_lpf_config cfg =
                ma_lpf_config_init(ma_format_f32, ch, sr, double(clampedCutoff), 2);
            ma_lpf_node_reinit(&cfg, es.lpf.get());
            es.appliedCutoff = clampedCutoff;
        }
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
    cfg.onProcess = &Impl::onAudioProcess;
    cfg.pProcessUserData = impl_.get();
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
    impl_->peakLinear.store(0.f, std::memory_order_relaxed);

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
    impl_->fadingOut.clear();
    impl_->oneShots.clear();
    impl_->entitySounds.clear();
    impl_->music.reset();
    for (std::size_t i = audioBusCount; i > 0; --i)
        ma_sound_group_uninit(&impl_->groups[i - 1]);
    ma_engine_uninit(&impl_->engine);
    impl_->initialized = false;
    impl_->deviceOpen = false;
    impl_->hasPrevListener = false;
    impl_->peakLinear.store(0.f, std::memory_order_relaxed);
}

bool AudioEngine::isDeviceOpen() const { return impl_ && impl_->deviceOpen; }

void AudioEngine::setAssetRoot(std::string_view root) {
    if (impl_)
        impl_->assetRoot = std::string(root);
}

std::string AudioEngine::assetRoot() const {
    return impl_ ? impl_->assetRoot : std::string{};
}

std::uint64_t AudioEngine::playOneShot(std::string_view path, float volume, float pitch,
                                       AudioBus bus) {
    if (!impl_->initialized)
        return 0;
    auto s = impl_->createSoundFromFile(path, bus, false, false);
    if (!s)
        return 0;
    impl_->enforceOneShotCap();
    float lenSec = 0.f;
    ma_sound_get_length_in_seconds(s.get(), &lenSec);
    ma_sound_set_volume(s.get(), std::max(0.f, volume));
    ma_sound_set_pitch(s.get(), std::clamp(pitch, 0.1f, 4.0f));
    ma_sound_start(s.get());
    std::uint64_t id = impl_->nextHandle++;
    Impl::ActiveSound entry;
    entry.sound = std::move(s);
    entry.bus = bus;
    entry.loadedPath = std::string(path);
    entry.lengthSec = double(lenSec);
    impl_->oneShots.emplace(id, std::move(entry));
    return id;
}

std::uint64_t AudioEngine::playAt(std::string_view path, const Vec3 &pos, float volume,
                                    float pitch, float minDist, float maxDist, AudioBus bus) {
    if (!impl_->initialized)
        return 0;
    auto s = impl_->createSoundFromFile(path, bus, true, false);
    if (!s)
        return 0;
    impl_->enforceOneShotCap();
    float lenSec = 0.f;
    ma_sound_get_length_in_seconds(s.get(), &lenSec);
    ma_sound_set_position(s.get(), pos.x, pos.y, pos.z);
    ma_sound_set_min_distance(s.get(), std::max(0.01f, minDist));
    ma_sound_set_max_distance(s.get(), std::max(minDist + 0.01f, maxDist));
    ma_sound_set_volume(s.get(), std::max(0.f, volume));
    ma_sound_set_pitch(s.get(), std::clamp(pitch, 0.1f, 4.0f));
    ma_sound_start(s.get());
    std::uint64_t id = impl_->nextHandle++;
    Impl::ActiveSound entry;
    entry.sound = std::move(s);
    entry.bus = bus;
    entry.loadedPath = std::string(path);
    entry.lengthSec = double(lenSec);
    impl_->oneShots.emplace(id, std::move(entry));
    return id;
}

void AudioEngine::playMusic(std::string_view path, float volume, float fadeSec) {
    if (!impl_->initialized)
        return;
    stopMusic(fadeSec);
    auto s = impl_->createSoundFromFile(path, AudioBus::Music, false, true, /*stream=*/true);
    if (!s)
        return;
    impl_->musicVol = std::clamp(volume, 0.f, 2.f);
    ma_sound_set_volume(s.get(), impl_->musicVol);
    if (fadeSec > 0.f)
        ma_sound_set_fade_in_milliseconds(s.get(), 0.f, 1.f, ma_uint64(fadeSec * 1000.f));
    ma_sound_start(s.get());
    impl_->music = std::move(s);
}

void AudioEngine::stopMusic(float fadeSec) {
    if (!impl_->initialized || !impl_->music)
        return;
    impl_->retireWithFade(std::move(impl_->music), nullptr, fadeSec);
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
        impl_->retireWithFade(std::move(it->second.sound), std::move(it->second.lpf), fadeOutSec);
        impl_->oneShots.erase(it);
    }
}

void AudioEngine::stopAll(float fadeOutSec, bool includeUi) {
    for (auto it = impl_->oneShots.begin(); it != impl_->oneShots.end();) {
        if (!includeUi && it->second.bus == AudioBus::Ui) {
            ++it;
            continue;
        }
        impl_->retireWithFade(std::move(it->second.sound), std::move(it->second.lpf), fadeOutSec);
        it = impl_->oneShots.erase(it);
    }
    for (auto &[id, es] : impl_->entitySounds)
        impl_->retireWithFade(std::move(es.sound), std::move(es.lpf), fadeOutSec);
    impl_->entitySounds.clear();
    stopMusic(fadeOutSec);
}

void AudioEngine::sync(Scene &scene, double dt, bool allowPlayOnStart, const Vec3 &listenerPos,
                       const Vec3 &listenerFwd, const Vec3 &listenerUp) {
    SOS_PROFILE_SCOPE_N("AudioEngine::update");
    if (!impl_->initialized)
        return;

    const std::string sceneRoot = scene.audio.assetRoot();
    ma_engine_listener_set_position(&impl_->engine, 0, listenerPos.x, listenerPos.y, listenerPos.z);
    ma_engine_listener_set_direction(&impl_->engine, 0, listenerFwd.x, listenerFwd.y, listenerFwd.z);
    ma_engine_listener_set_world_up(&impl_->engine, 0, listenerUp.x, listenerUp.y, listenerUp.z);
    if (impl_->hasPrevListener && dt > 1e-5) {
        Vec3 vel = clampDopplerVelocity((listenerPos - impl_->prevListenerPos) / float(dt));
        ma_engine_listener_set_velocity(&impl_->engine, 0, vel.x, vel.y, vel.z);
    }
    impl_->prevListenerPos = listenerPos;
    impl_->hasPrevListener = true;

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
                impl_->retireWithFade(std::move(it->second.sound), std::move(it->second.lpf),
                                      src->stopFadeSec);
                impl_->entitySounds.erase(it);
            }
            src->activeHandle = 0;
            src->wantStop = false;
            src->paused = false;
            continue;
        }

        if (src->wantPlay) {
            src->wantPlay = false;
            if (auto oldIt = impl_->entitySounds.find(uuid); oldIt != impl_->entitySounds.end()) {
                impl_->retireWithFade(std::move(oldIt->second.sound), std::move(oldIt->second.lpf),
                                      0.f);
                impl_->entitySounds.erase(oldIt);
            }
            auto s = impl_->createSoundFromFile(src->clipPath, src->bus, src->spatial, src->loop,
                                                /*stream=*/false, sceneRoot);
            if (s) {
                ma_sound_set_volume(s.get(), std::max(0.f, src->volume));
                if (src->fadeInSec > 0.f)
                    ma_sound_set_fade_in_milliseconds(s.get(), 0.f, 1.f,
                                                      ma_uint64(src->fadeInSec * 1000.f));
                ma_sound_start(s.get());
                src->activeHandle = uuid;
                Impl::ActiveSound entry;
                entry.sound = std::move(s);
                entry.bus = src->bus;
                entry.loadedPath = src->clipPath;
                impl_->entitySounds.emplace(uuid, std::move(entry));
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
                Vec3 vel = clampDopplerVelocity((wt.position - src->prevWorldPos) / float(dt));
                ma_sound_set_velocity(snd, vel.x, vel.y, vel.z);
            }
            impl_->updateEntityLpf(it->second, src->lowPassCutoff);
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

    // Pump headless node graph in noDevice mode so fades, playback lifetimes, and PCM meter advance.
    if (!impl_->deviceOpen && dt > 0.0) {
        const bool anyVoices = !impl_->oneShots.empty() || !impl_->entitySounds.empty() ||
                               impl_->music || !impl_->fadingOut.empty();
        if (anyVoices) {
            const ma_uint32 sr = ma_engine_get_sample_rate(&impl_->engine);
            const ma_uint32 ch = ma_engine_get_channels(&impl_->engine);
            const ma_uint64 frames = std::clamp<ma_uint64>(
                ma_uint64(std::llround(dt * double(sr))), 1, 4800);
            std::vector<float> scratch(std::size_t(frames) * std::size_t(ch), 0.f);
            ma_engine_read_pcm_frames(&impl_->engine, scratch.data(), frames, nullptr);
        } else {
            impl_->peakLinear.store(0.f, std::memory_order_relaxed);
        }
    }

    for (auto it = impl_->oneShots.begin(); it != impl_->oneShots.end();) {
        it->second.elapsedSec += std::max(0.0, dt);
        const bool finishedLength =
            !impl_->deviceOpen && it->second.lengthSec > 0.0 &&
            it->second.elapsedSec >= it->second.lengthSec + 0.05;
        if (!ma_sound_is_playing(it->second.sound.get()) || finishedLength)
            it = impl_->oneShots.erase(it);
        else
            ++it;
    }

    for (auto it = impl_->fadingOut.begin(); it != impl_->fadingOut.end();) {
        it->remainingSec -= std::max(0.0, dt);
        if (it->remainingSec <= 0.0 ||
            (impl_->deviceOpen && !ma_sound_is_playing(it->sound.get()))) {
            ma_sound_stop(it->sound.get());
            it = impl_->fadingOut.erase(it);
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
                              (impl_->music ? 1u : 0u) + impl_->fadingOut.size());
    float peak = impl_->peakLinear.load(std::memory_order_relaxed);
    if (peak <= 1e-5f)
        t.peakDb = -96.f;
    else
        t.peakDb = std::clamp(20.f * std::log10(peak), -96.f, 0.f);
    return t;
}

} // namespace sos
