#pragma once
#include "assets/FontAsset.hpp"
#include "assets/LoadResult.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include "audio/AudioLoader.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
namespace starta {
/// Non-owning weak cache for imported textures and 3D models keyed by canonical path.
/// Repeated loads of the same file return the same shared_ptr (enabling automatic GPU instancing).
class AssetCache {
  public:
    LoadResult<TextureImagePtr> texture(const std::filesystem::path &path, bool srgb = true,
                                        bool flipY = true) {
        std::string key = normalizeKey(path) + (srgb ? "|srgb" : "|lin") + (flipY ? "|fy" : "|nf");
        if (auto it = textures_.find(key); it != textures_.end())
            if (auto ptr = it->second.lock())
                return LoadResult<TextureImagePtr>::success(std::move(ptr));
        auto res = srgb ? TextureLoader::loadAlbedo(path, flipY)
                        : TextureLoader::loadLinear(path, flipY);
        if (res)
            textures_[key] = res.value;
        return res;
    }

    LoadResult<ModelAssetPtr> model(const std::filesystem::path &path) {
        std::string key = normalizeKey(path);
        if (auto it = models_.find(key); it != models_.end())
            if (auto ptr = it->second.lock())
                return LoadResult<ModelAssetPtr>::success(std::move(ptr));
        auto res = ModelLoader::load(path);
        if (res)
            models_[key] = res.value;
        return res;
    }

    LoadResult<AudioClipPtr> sound(const std::filesystem::path &path) {
        std::string key = normalizeKey(path);
        if (auto it = sounds_.find(key); it != sounds_.end())
            if (auto ptr = it->second.lock())
                return LoadResult<AudioClipPtr>::success(std::move(ptr));
        auto res = AudioLoader::load(path);
        if (res)
            sounds_[key] = res.value;
        return res;
    }

    LoadResult<FontAssetPtr> font(const std::filesystem::path &path, float pixelSize = 20.f) {
        int quantized = int(std::lround(std::clamp(pixelSize, 8.f, 128.f) * 2.f));
        std::string key = normalizeKey(path) + "|px=" + std::to_string(quantized);
        if (auto it = fonts_.find(key); it != fonts_.end())
            if (auto ptr = it->second.lock())
                return LoadResult<FontAssetPtr>::success(std::move(ptr));
        auto res = FontLoader::load(path, pixelSize);
        if (res)
            fonts_[key] = res.value;
        return res;
    }

    /// Removes expired weak_ptr entries whose assets are no longer referenced by any scene.
    void prune() {
        for (auto it = textures_.begin(); it != textures_.end();)
            it = it->second.expired() ? textures_.erase(it) : std::next(it);
        for (auto it = models_.begin(); it != models_.end();)
            it = it->second.expired() ? models_.erase(it) : std::next(it);
        for (auto it = sounds_.begin(); it != sounds_.end();)
            it = it->second.expired() ? sounds_.erase(it) : std::next(it);
        for (auto it = fonts_.begin(); it != fonts_.end();)
            it = it->second.expired() ? fonts_.erase(it) : std::next(it);
    }

    void clear() {
        textures_.clear();
        models_.clear();
        sounds_.clear();
        fonts_.clear();
    }
    std::size_t textureEntryCount() const { return textures_.size(); }
    std::size_t modelEntryCount() const { return models_.size(); }
    std::size_t soundEntryCount() const { return sounds_.size(); }
    std::size_t fontEntryCount() const { return fonts_.size(); }

  private:
    static std::string normalizeKey(const std::filesystem::path &path) {
        std::error_code ec;
        auto canon = std::filesystem::weakly_canonical(path, ec);
        return (ec ? path.lexically_normal() : canon).string();
    }
    std::unordered_map<std::string, std::weak_ptr<const TextureImage>> textures_;
    std::unordered_map<std::string, std::weak_ptr<const ModelAsset>> models_;
    std::unordered_map<std::string, std::weak_ptr<const AudioClip>> sounds_;
    std::unordered_map<std::string, std::weak_ptr<const FontAsset>> fonts_;
};
} // namespace starta
