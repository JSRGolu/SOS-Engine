#pragma once
#include "core/Math.hpp"
#include "render/MaterialAsset.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace sos {
class AssetCache;
class Entity;
class Scene;

struct SceneLoadResult {
    bool ok = false;
    std::size_t entitiesLoaded = 0;
    std::string error;
    explicit operator bool() const { return ok; }
};

/// Options controlling relative asset resolution & ID preservation during scene/prefab/material I/O.
struct SceneSerializeOptions {
    std::string assetRoot;       // Optional project root directory for resolving relative asset paths
    AssetCache *assets = nullptr; // Optional AssetCache for shared textures, models, and audio clips
    bool preserveIds = false;    // When true, preserves exact entity IDs & allocator watermark
};

/// Human-readable JSON snapshot serializer for SOS Scenes, Prefabs & Materials (pure SosCore).
namespace SceneSerializer {

inline constexpr int kCurrentSceneVersion = 2;

std::string serialize(const Scene &scene);
std::string serialize(const Scene &scene, std::string_view assetRoot);

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting = true);
SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            bool preserveIds);
SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            const SceneSerializeOptions &options);

/// Serializes a single entity's name, transform, and components (excluding hierarchy links).
std::string serializeEntity(const Entity &entity, std::string_view assetRoot = {});

/// Applies a single-entity JSON snapshot onto an existing entity in-place (preserves id & hierarchy).
bool applyEntitySnapshot(std::string_view json, Entity &entity,
                         const SceneSerializeOptions &options = {});

/// Serializes an entity and all of its descendants in parent-before-child order.
std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId,
                                   std::string_view assetRoot = {});

/// Spawns a serialized entity subtree into `scene`, optionally preserving IDs and attaching root under `overrideParentId`.
std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId = 0,
                                       bool preserveIds = false);
std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId,
                                       const SceneSerializeOptions &options);

/// Saves / instantiates reusable .sosprefab.json entity subtrees.
bool savePrefabFile(const std::string &path, const Scene &scene, std::uint64_t rootId,
                    std::string_view assetRoot = {});
std::uint64_t instantiatePrefabFile(const std::string &path, Scene &scene,
                                    std::uint64_t parentId = 0, Vec3 spawnPos = {},
                                    const SceneSerializeOptions &options = {});

/// Serializes / loads reusable .sosmat.json PBR Material Assets (including 6-channel texture maps).
std::string serializeMaterial(const MaterialAsset &mat, std::string_view assetRoot = {});
std::shared_ptr<MaterialAsset> deserializeMaterial(std::string_view json,
                                                   const SceneSerializeOptions &options = {});
bool saveMaterialFile(const std::string &path, const MaterialAsset &mat,
                      std::string_view assetRoot = {});
std::shared_ptr<MaterialAsset> loadMaterialFile(const std::string &path,
                                                const SceneSerializeOptions &options = {});

bool saveFile(const std::string &path, const Scene &scene, std::string_view assetRoot = {});

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting = true);
SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting,
                         const SceneSerializeOptions &options);

} // namespace SceneSerializer
} // namespace sos
