#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace sos {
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

bool saveFile(const std::string &path, const Scene &scene);

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting = true);

} // namespace SceneSerializer
} // namespace sos
