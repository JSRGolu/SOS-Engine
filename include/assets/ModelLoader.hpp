#pragma once
#include "assets/LoadResult.hpp"
#include "assets/ModelAsset.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
namespace sos {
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
};
} // namespace sos
