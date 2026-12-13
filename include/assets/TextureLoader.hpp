#pragma once
#include "assets/LoadResult.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
namespace sos {
/// Decodes PNG, JPEG, TGA, BMP, GIF and PSD images from disk or memory into TextureImage payloads.
/// Enforces SOS's color contract: sRGB for Base Color & Emissive, linear for Normal/Height/MR/AO.
class TextureLoader {
  public:
    static LoadResult<TextureImagePtr> loadAlbedo(const std::filesystem::path &path,
                                                  bool flipY = true);
    static LoadResult<TextureImagePtr> loadLinear(const std::filesystem::path &path,
                                                  bool flipY = true);
    static LoadResult<TextureImagePtr> loadAlbedoMemory(std::span<const std::uint8_t> bytes,
                                                        bool flipY = false);
    static LoadResult<TextureImagePtr> loadLinearMemory(std::span<const std::uint8_t> bytes,
                                                        bool flipY = false);
    /// Swizzles a glTF metallicRoughnessTexture (G=roughness, B=metallic) into SOS's
    /// packed linear layout (R=roughness, G=metallic, B=255, A=255).
    static TextureImagePtr swizzleGltfMetallicRoughness(const TextureImagePtr &gltfMr);
};
} // namespace sos
