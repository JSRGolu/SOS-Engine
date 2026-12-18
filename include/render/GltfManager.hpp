#pragma once
#include "scene/Scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace filament {
class Engine;
class Scene;
namespace gltfio {
class AssetLoader;
class FilamentAsset;
class MaterialProvider;
class ResourceLoader;
class TextureProvider;
} // namespace gltfio
} // namespace filament

namespace sos {

/// Manages glTF 2.0 / GLB assets via Filament's gltfio (AssetLoader, ResourceLoader, Animator).
class GltfManager {
  public:
    void init(filament::Engine *engine, filament::Scene *scene);
    void clear();

    /// Syncs all entities with GltfModelComponent, steps gltfio::Animator, and updates transforms.
    void syncAndAnimate(const Scene &scene, float dt);

    /// Returns animation clip names for a loaded glTF path (empty if not loaded).
    std::vector<std::string> animationNames(const std::string &path) const;

    void accumulateStats(std::uint32_t &drawCalls, std::uint32_t &triangles) const;

  private:
    struct LoadedEntry {
        std::string path;
        filament::gltfio::FilamentAsset *asset = nullptr;
        bool inScene = false;
    };

    LoadedEntry *loadOrGet(std::uint64_t uuid, const std::string &path);
    void destroyEntry(LoadedEntry &entry);

    filament::Engine *engine_ = nullptr;
    filament::Scene *scene_ = nullptr;
    filament::gltfio::MaterialProvider *matProvider_ = nullptr;
    filament::gltfio::AssetLoader *assetLoader_ = nullptr;
    filament::gltfio::ResourceLoader *resourceLoader_ = nullptr;
    filament::gltfio::TextureProvider *stbProvider_ = nullptr;
    filament::gltfio::TextureProvider *ktxProvider_ = nullptr;

    std::unordered_map<std::uint64_t, LoadedEntry> entries_;
};

} // namespace sos
