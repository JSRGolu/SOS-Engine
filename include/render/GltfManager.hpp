#pragma once
#include "scene/Scene.hpp"
#include "scene/TransformComponent.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace utils {
class NameComponentManager;
}

namespace filament {
class Engine;
class Scene;
namespace gltfio {
class AssetLoader;
class FilamentAsset;
class FilamentInstance;
class MaterialProvider;
class ResourceLoader;
class TextureProvider;
} // namespace gltfio
} // namespace filament

namespace sos {

/// Manages glTF 2.0 / GLB assets via Filament's gltfio with shared template instancing,
/// sandboxed external URI resolution, negative caching, 2-clip crossfading, bone sockets,
/// and renderable-to-entity picking lookup.
class GltfManager {
  public:
    GltfManager() = default;
    ~GltfManager();

    GltfManager(const GltfManager &) = delete;
    GltfManager &operator=(const GltfManager &) = delete;

    void init(filament::Engine *engine, filament::Scene *scene);
    void clear();

    /// Syncs all entities with GltfModelComponent, steps gltfio::Animator, and updates transforms.
    void syncAndAnimate(const Scene &scene, float dt);

    /// Returns animation clip names for a loaded glTF path (empty if not loaded).
    std::vector<std::string> animationNames(const std::string &path) const;

    void accumulateStats(std::uint32_t &drawCalls, std::uint32_t &triangles) const;

    std::size_t templateCount() const;
    std::size_t activeInstanceCount() const;

    void invalidatePath(const std::string &path);
    void clearFailedCache();

    /// Returns the world-space transform of a named glTF node/bone on an active entity instance.
    std::optional<WorldTransform> getBoneWorldTransform(std::uint64_t entityUuid,
                                                        const std::string &boneName) const;

    /// Returns all named nodes/bones on an active entity instance.
    std::vector<std::string> boneNames(std::uint64_t entityUuid) const;

    /// Maps a Filament renderable/node entity id back to its owning SOS entity UUID (0 if unknown).
    std::uint64_t entityUuidForRenderable(std::uint32_t filEntityId) const;
    const std::unordered_map<std::uint32_t, std::uint64_t> &renderableToUuidMap() const {
        return filEntityToUuid_;
    }

  private:
    struct TemplateAsset {
        std::string pathKey;
        filament::gltfio::FilamentAsset *asset = nullptr;
        std::vector<filament::gltfio::FilamentInstance *> allInstances;
        std::vector<filament::gltfio::FilamentInstance *> freeInstances;
        std::vector<std::string> nodeNames;
        std::vector<std::string> clipNames;
        std::uint32_t triangleCount = 0;
    };

    struct AnimRuntime {
        bool hasInitialized = false;
        int clip = 0;
        float time = 0.0f;
        int prevClip = -1;
        float prevTime = 0.0f;
        float blendDuration = 0.0f;
        float blendElapsed = 0.0f;
        int lastExternalClip = 0;
        float lastExternalTime = 0.0f;
    };

    struct InstanceEntry {
        std::string pathKey;
        filament::gltfio::FilamentInstance *instance = nullptr;
        bool inScene = false;
        bool castsShadow = true;
        bool castsShadowSynced = false;
        AnimRuntime anim{};
    };

    TemplateAsset *loadOrGetTemplate(const std::string &rawPath, const std::string &pathKey);
    InstanceEntry *acquireEntityInstance(std::uint64_t uuid, const std::string &rawPath);
    void releaseEntityInstance(std::uint64_t uuid, InstanceEntry &entry);
    void pruneUnusedTemplates();

    static std::string normalizePathKey(const std::string &path);

    filament::Engine *engine_ = nullptr;
    filament::Scene *scene_ = nullptr;
    utils::NameComponentManager *nameManager_ = nullptr;
    filament::gltfio::MaterialProvider *matProvider_ = nullptr;
    filament::gltfio::AssetLoader *assetLoader_ = nullptr;
    filament::gltfio::ResourceLoader *resourceLoader_ = nullptr;
    filament::gltfio::TextureProvider *stbProvider_ = nullptr;
    filament::gltfio::TextureProvider *ktxProvider_ = nullptr;

    std::unordered_map<std::string, TemplateAsset> templates_;
    std::unordered_map<std::uint64_t, InstanceEntry> entries_;
    std::unordered_map<std::uint32_t, std::uint64_t> filEntityToUuid_;
    std::unordered_set<std::string> failedPaths_;
};

} // namespace sos
