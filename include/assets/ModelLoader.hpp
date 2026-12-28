#pragma once
#include "assets/LoadResult.hpp"
#include "assets/ModelAsset.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace sos {
/// Lightweight pure-CPU indexed triangle geometry extracted from a glTF/GLB asset
/// (world-baked across the node hierarchy) for Jolt Physics, Recast NavMesh, and picking.
struct GltfExtractedGeometry {
    std::vector<Vec3> positions;
    std::vector<std::uint32_t> indices;
    Vec3 boundsMin{0.f, 0.f, 0.f};
    Vec3 boundsMax{0.f, 0.f, 0.f};
    bool valid = false;
};

/// Imports 3D models, PBR materials, node hierarchies, skeletons and animations from
/// Wavefront (.obj + .mtl) and glTF 2.0 (.glb / .gltf) files or in-memory buffers.
class ModelLoader {
  public:
    /// Auto-detects format from file extension (.obj, .glb, .gltf).
    static LoadResult<ModelAssetPtr> load(const std::filesystem::path &path);
    static LoadResult<ModelAssetPtr> loadObj(const std::filesystem::path &path);
    static LoadResult<ModelAssetPtr> loadObjMemory(std::string_view objText,
                                                   std::string_view mtlText = {},
                                                   const std::filesystem::path &baseDir = {});
    static LoadResult<ModelAssetPtr> loadGltf(const std::filesystem::path &path);
    static LoadResult<ModelAssetPtr> loadGlbMemory(std::span<const std::uint8_t> bytes,
                                                   const std::filesystem::path &baseDir = {});

    /// Thread-safe, bounded-LRU cached geometry extraction for glTF 2.0 / GLB files.
    static std::shared_ptr<const GltfExtractedGeometry> extractGltfGeometry(const std::string &path);
    static void clearExtractedGeometryCache();
};
} // namespace sos
