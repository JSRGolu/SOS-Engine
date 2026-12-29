#pragma once
#include "assets/LoadResult.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>
namespace sos {
/// Decoded floating-point HDR equirectangular image payload (RGB32F).
struct HdrImage {
    unsigned width = 0, height = 0;
    std::vector<float> pixels; // width * height * 3 floats (linear RGB)
    bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == std::size_t(width) * std::size_t(height) * 3;
    }
};
using HdrImagePtr = std::shared_ptr<const HdrImage>;

/// Decodes PNG, JPEG, TGA, BMP, GIF, PSD and HDR images from disk or memory.
/// Enforces SOS's color contract: sRGB for Base Color & Emissive, linear for Normal/Height/MR/AO/HDR.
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
    static LoadResult<HdrImagePtr> loadHdr(const std::filesystem::path &path);
    /// Swizzles a glTF metallicRoughnessTexture (G=roughness, B=metallic) into SOS's
    /// packed linear layout (R=roughness, G=metallic, B=255, A=255).
    static TextureImagePtr swizzleGltfMetallicRoughness(const TextureImagePtr &gltfMr);
};
} // namespace sos
