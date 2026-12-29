#pragma once
#include "assets/FontAsset.hpp"
#include "assets/LoadResult.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace sos {
/// Thread-safe cache for imported textures, 3D models, and fonts keyed by canonical path.
/// Maintains weak_ptr deduplication plus a bounded soft-retention LRU so rapid scene reloads
/// and PIE cycles avoid re-reading disk, while prune() drops soft pins and reclaims unused entries.
class AssetCache {
  public:
    static constexpr std::size_t kDefaultSoftRetention = 32;

    AssetCache() = default;
    AssetCache(const AssetCache &) = delete;
    AssetCache &operator=(const AssetCache &) = delete;
    AssetCache(AssetCache &&) = delete;
    AssetCache &operator=(AssetCache &&) = delete;

    LoadResult<TextureImagePtr> texture(const std::filesystem::path &path, bool srgb = true,
                                        bool flipY = true) {
        const std::string key =
            normalizeKey(path) + (srgb ? "|srgb" : "|lin") + (flipY ? "|fy" : "|nf");
        const std::string lruKey = "tex:" + key;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = textures_.find(key); it != textures_.end()) {
                if (auto ptr = it->second.lock()) {
                    touchSoftLocked(lruKey, ptr);
                    return LoadResult<TextureImagePtr>::success(std::move(ptr));
                }
            }
        }
        auto res = srgb ? TextureLoader::loadAlbedo(path, flipY)
                        : TextureLoader::loadLinear(path, flipY);
        if (res && res.value) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = textures_.find(key); it != textures_.end()) {
                if (auto existing = it->second.lock()) {
                    touchSoftLocked(lruKey, existing);
                    return LoadResult<TextureImagePtr>::success(std::move(existing));
                }
            }
            textures_[key] = res.value;
            touchSoftLocked(lruKey, res.value);
        }
        return res;
    }

    LoadResult<ModelAssetPtr> model(const std::filesystem::path &path) {
        const std::string key = normalizeKey(path);
        const std::string lruKey = "mod:" + key;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = models_.find(key); it != models_.end()) {
                if (auto ptr = it->second.lock()) {
                    touchSoftLocked(lruKey, ptr);
                    return LoadResult<ModelAssetPtr>::success(std::move(ptr));
                }
            }
        }
        auto res = ModelLoader::load(path);
        if (res && res.value) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = models_.find(key); it != models_.end()) {
                if (auto existing = it->second.lock()) {
                    touchSoftLocked(lruKey, existing);
                    return LoadResult<ModelAssetPtr>::success(std::move(existing));
                }
            }
            models_[key] = res.value;
            touchSoftLocked(lruKey, res.value);
        }
        return res;
    }

    LoadResult<FontAssetPtr> font(const std::filesystem::path &path, float pixelSize = 20.f) {
        const int quantized = int(std::lround(std::clamp(pixelSize, 8.f, 128.f) * 2.f));
        const std::string key = normalizeKey(path) + "|px=" + std::to_string(quantized);
        const std::string lruKey = "fnt:" + key;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = fonts_.find(key); it != fonts_.end()) {
                if (auto ptr = it->second.lock()) {
                    touchSoftLocked(lruKey, ptr);
                    return LoadResult<FontAssetPtr>::success(std::move(ptr));
                }
            }
        }
        auto res = FontLoader::load(path, pixelSize);
        if (res && res.value) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto it = fonts_.find(key); it != fonts_.end()) {
                if (auto existing = it->second.lock()) {
                    touchSoftLocked(lruKey, existing);
                    return LoadResult<FontAssetPtr>::success(std::move(existing));
                }
            }
            fonts_[key] = res.value;
            touchSoftLocked(lruKey, res.value);
        }
        return res;
    }

    void setSoftRetentionCapacity(std::size_t capacity) {
        std::lock_guard<std::mutex> lock(mutex_);
        softRetentionCapacity_ = capacity;
        evictOverflowLocked();
    }

    std::size_t softRetentionCapacity() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return softRetentionCapacity_;
    }

    std::size_t softRetentionCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return softLru_.size();
    }

    /// Drops soft-retention pins and removes expired weak_ptr entries no longer held externally.
    void prune() {
        std::lock_guard<std::mutex> lock(mutex_);
        softLru_.clear();
        softLruIndex_.clear();
        for (auto it = textures_.begin(); it != textures_.end();)
            it = it->second.expired() ? textures_.erase(it) : std::next(it);
        for (auto it = models_.begin(); it != models_.end();)
            it = it->second.expired() ? models_.erase(it) : std::next(it);
        for (auto it = fonts_.begin(); it != fonts_.end();)
            it = it->second.expired() ? fonts_.erase(it) : std::next(it);
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        softLru_.clear();
        softLruIndex_.clear();
        textures_.clear();
        models_.clear();
        fonts_.clear();
    }

    std::size_t textureEntryCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return textures_.size();
    }
    std::size_t modelEntryCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return models_.size();
    }
    std::size_t fontEntryCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return fonts_.size();
    }

  private:
    using LruList = std::list<std::pair<std::string, std::shared_ptr<const void>>>;

    void touchSoftLocked(const std::string &lruKey, std::shared_ptr<const void> asset) {
        if (softRetentionCapacity_ == 0)
            return;
        auto it = softLruIndex_.find(lruKey);
        if (it != softLruIndex_.end()) {
            it->second->second = std::move(asset);
            softLru_.splice(softLru_.begin(), softLru_, it->second);
            return;
        }
        softLru_.emplace_front(lruKey, std::move(asset));
        softLruIndex_[lruKey] = softLru_.begin();
        evictOverflowLocked();
    }

    void evictOverflowLocked() {
        while (softLru_.size() > softRetentionCapacity_) {
            softLruIndex_.erase(softLru_.back().first);
            softLru_.pop_back();
        }
    }

    static std::string normalizeKey(const std::filesystem::path &path) {
        std::error_code ec;
        auto canon = std::filesystem::weakly_canonical(path, ec);
        return (ec ? path.lexically_normal() : canon).string();
    }

    mutable std::mutex mutex_;
    std::size_t softRetentionCapacity_ = kDefaultSoftRetention;
    LruList softLru_;
    std::unordered_map<std::string, LruList::iterator> softLruIndex_;
    std::unordered_map<std::string, std::weak_ptr<const TextureImage>> textures_;
    std::unordered_map<std::string, std::weak_ptr<const ModelAsset>> models_;
    std::unordered_map<std::string, std::weak_ptr<const FontAsset>> fonts_;
};
} // namespace sos
