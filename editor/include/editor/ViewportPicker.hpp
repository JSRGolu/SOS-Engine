#pragma once
#include "editor/EditorCamera.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <unordered_map>
#include <utility>

namespace sos::editor {

struct PickResult {
    std::uint64_t entityId = 0;
    double distance = 0.0;
    bool isIcon = false;
};

/// Pure headless 3D viewport entity picker supporting collider-less meshes (non-uniform & negative
/// scale via inverseAffine + cached local AABB + double-sided Möller-Trumbore), skinned/instanced
/// meshes, and screen-space helper icons (lights, probes, audio, particles, empties).
class ViewportPicker {
    mutable std::unordered_map<const Mesh *, std::pair<Vec3, Vec3>> localAabbCache_;

  public:
    std::pair<Vec3, Vec3> meshLocalBounds(const Mesh &mesh) const;
    PickResult pick(const Scene &scene, const EditorCamera &cam, double localX, double localY,
                    const FrameSize &vpFrame) const;
};

} // namespace sos::editor
