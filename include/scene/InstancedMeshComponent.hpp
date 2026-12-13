#pragma once
#include "scene/MeshComponent.hpp"
#include "scene/TransformComponent.hpp"
#include <vector>
namespace sos {
/// One static or semi-static instance inside an InstancedMeshComponent.
struct MeshInstance {
    Vec3 position{}, rotation{}, scale{1, 1, 1};
    Vec3 tint{1, 1, 1};
    float emission = 0;
};
/// Renders thousands of identical props (trees, posts, rocks, grass) in a single GPU instanced
/// draw call without allocating individual Scene entities. Supports cluster-level frustum culling.
struct InstancedMeshComponent {
    MeshAsset asset;
    UvAsset uvs;
    MaterialPtr material;
    std::vector<MeshInstance> instances;
    bool visible = true;
    bool castsShadow = true;
    bool doubleSided = false;
    float maxDrawDistance = 0;
    float shadowMaxDistance = 0;
    std::vector<LodLevel> lods;
    /// Set dirty = true after modifying `instances` so cached world matrices & bounds refresh.
    bool dirty = true;

    void add(Vec3 position, Vec3 scale = {1, 1, 1}, Vec3 rotation = {}, Vec3 tint = {1, 1, 1},
             float emission = 0) {
        instances.push_back({position, rotation, scale, tint, emission});
        dirty = true;
    }
    void clear() {
        instances.clear();
        dirty = true;
    }
};
} // namespace sos
