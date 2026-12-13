#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace sos {
class Entity;
class Scene;

struct SceneLoadResult {
    bool ok = false;
    std::size_t entitiesLoaded = 0;
    std::string error;
    explicit operator bool() const { return ok; }
};

/// Zero-dependency human-readable JSON snapshot serializer for SOS Scenes (pure SosCore).
/// Preserves lighting, PostSettings, CameraRig, entity hierarchies, transforms, primitive meshes,
/// PBR/transparent materials, colliders (with layers/masks), rigid bodies, lights, probes,
/// particle emitters, and 3D ribbon trails.
namespace SceneSerializer {

std::string serialize(const Scene &scene);

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting = true);

/// Extended overload that optionally preserves exact entity IDs & allocator watermark (for PIE/Undo).
SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            bool preserveIds);

/// Serializes a single entity's name, transform, and components (excluding hierarchy links).
std::string serializeEntity(const Entity &entity);

/// Applies a single-entity JSON snapshot onto an existing entity in-place (preserves id & hierarchy).
bool applyEntitySnapshot(std::string_view json, Entity &entity);

/// Serializes an entity and all of its descendants in parent-before-child order.
std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId);

/// Spawns a serialized entity subtree into `scene`, optionally preserving IDs and attaching root under `overrideParentId`.
std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId = 0,
                                       bool preserveIds = false);

bool saveFile(const std::string &path, const Scene &scene);

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting = true);

} // namespace SceneSerializer
} // namespace sos
