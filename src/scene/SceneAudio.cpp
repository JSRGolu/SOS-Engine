#include "scene/SceneAudio.hpp"
#include "assets/AssetPaths.hpp"
#include "render/Camera.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <filesystem>

namespace sos {

std::string SceneAudio::resolveClipPath(std::string_view path) const {
    if (path.empty() || assetRoot_.empty())
        return std::string(path);
    std::filesystem::path p = AssetPaths::utf8ToPath(path);
    if (p.is_absolute())
        return std::string(path);
    std::error_code ec;
    std::filesystem::path candidate = AssetPaths::utf8ToPath(assetRoot_) / p;
    if (std::filesystem::exists(candidate, ec))
        return AssetPaths::pathToUtf8(candidate);
    return std::string(path);
}

void SceneAudio::setAssetRoot(std::string_view root) {
    assetRoot_ = std::string(root);
    if (engine_)
        engine_->setAssetRoot(assetRoot_);
}

void SceneAudio::attach(IAudioBackend *engine) {
    if (engine_ == engine)
        return;
    engine_ = engine;
    if (!engine_)
        return;
    if (!assetRoot_.empty())
        engine_->setAssetRoot(assetRoot_);
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        engine_->setBusVolume(AudioBus(i), busVols_[i]);
        engine_->setBusMuted(AudioBus(i), busMuted_[i]);
    }
    for (const auto &p : pendingOneShots_) {
        std::string resolved = resolveClipPath(p.path);
        if (p.spatial)
            engine_->playAt(resolved, p.pos, p.volume, p.pitch, p.minDist, p.maxDist, p.bus);
        else
            engine_->playOneShot(resolved, p.volume, p.pitch, p.bus);
    }
    pendingOneShots_.clear();
    if (hasPendingMusic_) {
        engine_->playMusic(resolveClipPath(pendingMusicPath_), pendingMusicVol_, pendingMusicFade_);
        hasPendingMusic_ = false;
        musicPlaying_ = true;
    }
}

void SceneAudio::detach(float fadeOutSec) {
    if (engine_)
        engine_->stopAll(fadeOutSec, false);
    engine_ = nullptr;
    musicPlaying_ = false;
}

std::uint64_t SceneAudio::playOneShot(std::string_view path, float volume, float pitch,
                                      AudioBus bus) {
    if (path.empty())
        return 0;
    if (engine_)
        return engine_->playOneShot(resolveClipPath(path), volume, pitch, bus);
    pendingOneShots_.push_back(
        {std::string(path), {}, volume, pitch, 2.f, 36.f, bus, false});
    return 0;
}

std::uint64_t SceneAudio::playAt(std::string_view path, Vec3 worldPos, float volume, float pitch,
                                 float minDist, float maxDist, AudioBus bus) {
    if (path.empty())
        return 0;
    if (engine_)
        return engine_->playAt(resolveClipPath(path), worldPos, volume, pitch, minDist, maxDist,
                               bus);
    pendingOneShots_.push_back(
        {std::string(path), worldPos, volume, pitch, minDist, maxDist, bus, true});
    return 0;
}

void SceneAudio::playMusic(std::string_view path, float volume, float fadeSeconds) {
    pendingMusicPath_ = std::string(path);
    pendingMusicVol_ = std::clamp(volume, 0.f, 2.f);
    pendingMusicFade_ = fadeSeconds;
    if (engine_) {
        engine_->playMusic(resolveClipPath(path), pendingMusicVol_, fadeSeconds);
        hasPendingMusic_ = false;
        musicPlaying_ = !path.empty();
    } else {
        hasPendingMusic_ = !path.empty();
    }
}

void SceneAudio::stopMusic(float fadeSeconds) {
    hasPendingMusic_ = false;
    musicPlaying_ = false;
    if (engine_)
        engine_->stopMusic(fadeSeconds);
}

void SceneAudio::setMusicVolume(float volume) {
    pendingMusicVol_ = std::clamp(volume, 0.f, 2.f);
    if (engine_)
        engine_->setMusicVolume(pendingMusicVol_);
}

void SceneAudio::setBusVolume(AudioBus bus, float volume) {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    busVols_[idx] = std::clamp(volume, 0.f, 2.f);
    if (engine_)
        engine_->setBusVolume(bus, busVols_[idx]);
}

void SceneAudio::setBusMuted(AudioBus bus, bool muted) {
    std::size_t idx = std::min<std::size_t>(std::size_t(bus), audioBusCount - 1);
    busMuted_[idx] = muted;
    if (engine_)
        engine_->setBusMuted(bus, muted);
}

void SceneAudio::setReverb(ReverbPreset preset) { reverb_ = preset; }

void SceneAudio::stopAll(float fadeOutSec, bool includeUi) {
    pendingOneShots_.clear();
    hasPendingMusic_ = false;
    musicPlaying_ = false;
    if (engine_)
        engine_->stopAll(fadeOutSec, includeUi);
}

void SceneAudio::sync(Scene &scene, double dt, bool allowPlayOnStart,
                      const Camera *listenerOverride) {
    if (!engine_)
        return;
    const Camera &cam = listenerOverride ? *listenerOverride : scene.rig.camera;
    engine_->sync(scene, dt, allowPlayOnStart, cam.position, cam.forward(), Vec3{0.0, 1.0, 0.0});
}

} // namespace sos
