#pragma once
#include "mesh/MarchingCubes.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace sos {
using MeshAsset = std::shared_ptr<const Mesh>;
/// Optional per-vertex UV coordinates (2 floats per vertex) kept separate from Vertex (9 floats)
/// so procedural mesh determinism hashes remain unchanged.
using UvAsset = std::shared_ptr<const std::vector<float>>;

/// Optional per-vertex skeletal skinning weights (4 bone indices + 4 normalized weights per vertex).
struct SkinData {
    std::vector<std::uint8_t> joints; // 4 * vertexCount
    std::vector<float> weights;       // 4 * vertexCount
    bool validFor(std::size_t vertices) const {
        return joints.size() == vertices * 4 && weights.size() == vertices * 4;
    }
};
using SkinDataPtr = std::shared_ptr<const SkinData>;

struct LodLevel {
    MeshAsset mesh;
    float maxDistance = 0; // Use this mesh when camera distance <= maxDistance (sorted ascending).
    UvAsset uvs;
};
struct MeshComponent {
    MeshAsset asset;
    Vec3 tint{1, 1, 1};
    float emission = 0;
    bool visible = true;
    bool castsShadow = true;
    MaterialPtr material;            // Optional PBR material & 6-channel textures (v0.2+)
    bool doubleSided = false;        // Disable back-face culling when true (v0.3+)
    float maxDrawDistance = 0;       // 0 = unlimited; cull entity beyond this distance (v0.3+)
    float shadowMaxDistance = 0;     // 0 = unlimited; skip shadow pass beyond this distance (v0.3+)
    std::vector<LodLevel> lods;      // Optional ascending distance LOD overrides (v0.3+)
    UvAsset uvs;                     // Optional per-vertex UVs for imported .obj/.glb (v0.3 M2)
    SkinDataPtr skin;                // Optional skeletal skinning weights (v0.3 M2)
    std::string sourceTag;           // Optional primitive/asset tag for SceneSerializer (v0.3 M5)

    /// Selects the active mesh (and matching UVs) for a given camera distance.
    std::pair<const MeshAsset &, const UvAsset &> selectLod(double distance) const {
        for (const auto &lod : lods)
            if (lod.mesh && distance <= double(lod.maxDistance))
                return {lod.mesh, lod.uvs ? lod.uvs : uvs};
        return {asset, uvs};
    }
};
} // namespace sos
