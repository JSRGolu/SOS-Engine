#pragma once
#include "editor/EditorCamera.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>

namespace sos::editor {

struct PickResult {
    std::uint64_t entityId = 0;
    double distance = 0.0;
    bool isIcon = false;
};

/// Pure headless 3D viewport entity picker supporting collider-less meshes (non-uniform & negative
/// scale via inverseAffine + cached local AABB + double-sided Möller-Trumbore), glTF models,
/// character controllers, terrains, skinned/instanced meshes, and screen-space helper icons.
class ViewportPicker {
    mutable std::unordered_map<const Mesh *, std::pair<Vec3, Vec3>> localAabbCache_;
    mutable std::unordered_map<std::string, std::pair<Vec3, Vec3>> gltfAabbCache_;

  public:
    std::pair<Vec3, Vec3> meshLocalBounds(const Mesh &mesh) const;
    std::pair<Vec3, Vec3> gltfLocalBounds(const std::string &path) const;
    PickResult pick(const Scene &scene, const EditorCamera &cam, double localX, double localY,
                    const FrameSize &vpFrame) const;
};

} // namespace sos::editor
