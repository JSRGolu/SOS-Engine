#pragma once
#include "core/Math.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace sos {
/// A single joint in a skeletal hierarchy with its inverse bind-pose matrix.
struct Bone {
    std::string name;
    int nodeIndex = -1; // Index into ModelAsset::nodes
    Mat4 inverseBind = Mat4::identity();
};

/// Immutable skeleton shared across instances of a rigged ModelAsset.
struct Skeleton {
    static constexpr std::size_t maxBones = 128;
    std::vector<Bone> bones;
};
using SkeletonPtr = std::shared_ptr<const Skeleton>;

/// Attached to a skinned MeshComponent entity. Holds the spawned bone entity IDs and the
/// per-frame skinning matrix palette uploaded to BoneBlock (UBO binding 1) on the GPU.
struct SkinnedMeshComponent {
    SkeletonPtr skeleton;
    std::vector<std::uint64_t> boneEntities; // Parallel to skeleton->bones; 0 = identity
    std::vector<Mat4> palette;               // Computed each frame by AnimationPlayer / Renderer
};
} // namespace sos
