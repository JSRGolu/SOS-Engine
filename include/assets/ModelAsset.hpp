#pragma once
#include "core/Math.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/SkinnedMeshComponent.hpp"
#include <memory>
#include <string>
#include <vector>
namespace sos {
class Entity;
class Scene;

/// One renderable primitive (single material) inside a ModelAsset.
struct SubMesh {
    std::string name;
    MeshAsset mesh;
    UvAsset uvs;
    SkinDataPtr skin;
    MaterialPtr material;
    int skeletonIndex = -1; // Index into ModelAsset::skeletons (-1 = rigid/static)
    bool doubleSided = false;
    Vec3 boundsMin{}, boundsMax{};
};

/// One transform node in a loaded model's scene graph (maps to an Entity on spawn).
struct ModelNode {
    std::string name;
    int parentIndex = -1; // -1 = child of spawned model root
    Vec3 position{}, scale{1, 1, 1};
    Quat rotation = Quat::identity();
    std::vector<int> subMeshes; // Indices into ModelAsset::subMeshes
};

enum class InterpMode { Linear, Step };

template <class T> struct AnimKey {
    double time = 0;
    T value{};
};

/// Per-node TRS animation channel (glTF animations).
struct NodeChannel {
    int nodeIndex = -1;
    InterpMode posInterp = InterpMode::Linear;
    InterpMode rotInterp = InterpMode::Linear;
    InterpMode scaleInterp = InterpMode::Linear;
    std::vector<AnimKey<Vec3>> positions;
    std::vector<AnimKey<Quat>> rotations;
    std::vector<AnimKey<Vec3>> scales;
};

struct AnimationClip {
    std::string name;
    double duration = 0;
    std::vector<NodeChannel> channels;
};

/// Immutable imported 3D asset (from .obj/.mtl or .glb/.gltf). Shareable across any number of
/// spawned instances; static sub-meshes automatically batch via GPU instancing.
struct ModelAsset {
    std::vector<SubMesh> subMeshes;
    std::vector<ModelNode> nodes;
    std::vector<SkeletonPtr> skeletons;
    std::vector<AnimationClip> clips;
    Vec3 boundsMin{}, boundsMax{};
    double boundingRadius = 1.;
    std::string sourcePath; // Optional UTF-8 path set by ModelLoader / ProjectWorkspace

    void recomputeBounds();
    /// Instantiates the model's node hierarchy, meshes, materials, skeletons and AnimationPlayer
    /// under a new root Entity in `scene`. Optional `assetTagPath` overrides `sourcePath` for
    /// project-relative `MeshComponent::sourceTag` round-trip serialization.
    Entity &spawnInto(Scene &scene, std::string name, Vec3 position = {},
                      std::string_view assetTagPath = {}) const;
};
using ModelAssetPtr = std::shared_ptr<const ModelAsset>;
} // namespace sos
