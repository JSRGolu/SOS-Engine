#include "assets/TextureLoader.hpp"
#include "assets/AssetPaths.hpp"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_NO_PNM
#define STBI_NO_PIC
#define STBI_MAX_DIMENSIONS 16384
#define STBI_FAILURE_USERMSG
#if defined(__aarch64__) || defined(_M_ARM64)
#define STBI_NEON
#endif
#include <stb/stb_image.h>
#include <climits>
#include <cstring>
#include <fstream>
#include <memory>
#include <new>
namespace sos {
namespace {
constexpr std::size_t kMaxImageFileBytes = 128ull * 1024ull * 1024ull;
constexpr std::uint64_t kMaxImagePixels = 64ull * 1024ull * 1024ull; // 256 MiB RGBA max

LoadResult<TextureImagePtr> decodeMemory(std::span<const std::uint8_t> bytes, bool srgb,
                                         bool flipY) {
    if (bytes.empty())
        return LoadResult<TextureImagePtr>::failure("Empty image buffer");
    if (bytes.size() > kMaxImageFileBytes || bytes.size() > std::size_t(INT_MAX))
        return LoadResult<TextureImagePtr>::failure("Image buffer exceeds maximum allowed size");

    int infoW = 0, infoH = 0, infoComp = 0;
    if (stbi_info_from_memory(bytes.data(), int(bytes.size()), &infoW, &infoH, &infoComp)) {
        if (infoW <= 0 || infoH <= 0 || infoW > STBI_MAX_DIMENSIONS || infoH > STBI_MAX_DIMENSIONS ||
            std::uint64_t(infoW) * std::uint64_t(infoH) > kMaxImagePixels) {
            return LoadResult<TextureImagePtr>::failure("Image dimensions exceed safety budget");
        }
    }

    stbi_set_flip_vertically_on_load_thread(flipY ? 1 : 0);
    int w = 0, h = 0, channels = 0;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> raw(
        stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &channels, 4),
        &stbi_image_free);
    if (!raw || w <= 0 || h <= 0 ||
        std::uint64_t(w) * std::uint64_t(h) > kMaxImagePixels) {
        const char *reason = stbi_failure_reason();
        return LoadResult<TextureImagePtr>::failure(reason ? reason : "Failed to decode image");
    }
    try {
        auto img = std::make_shared<TextureImage>();
        img->width = unsigned(w);
        img->height = unsigned(h);
        img->srgb = srgb;
        img->topDown = !flipY;
        img->pixels.resize(std::size_t(w) * std::size_t(h) * 4);
        std::memcpy(img->pixels.data(), raw.get(), img->pixels.size());
        return LoadResult<TextureImagePtr>::success(std::move(img));
    } catch (const std::bad_alloc &) {
        return LoadResult<TextureImagePtr>::failure("Out of memory decoding image");
    }
}
LoadResult<TextureImagePtr> decodeFile(const std::filesystem::path &path, bool srgb, bool flipY) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return LoadResult<TextureImagePtr>::failure("Could not open image: " +
                                                    AssetPaths::pathToUtf8(path));
    auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz == 0)
        return LoadResult<TextureImagePtr>::failure("Empty image file: " +
                                                    AssetPaths::pathToUtf8(path));
    if (fsz > kMaxImageFileBytes)
        return LoadResult<TextureImagePtr>::failure("Image file exceeds size limit: " +
                                                    AssetPaths::pathToUtf8(path));
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return LoadResult<TextureImagePtr>::failure("Could not open image: " +
                                                    AssetPaths::pathToUtf8(path));
    try {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fsz));
        if (!in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(fsz)))
            return LoadResult<TextureImagePtr>::failure("Could not read image: " +
                                                        AssetPaths::pathToUtf8(path));
        auto res = decodeMemory(bytes, srgb, flipY);
        if (res && res.value) {
            auto mut = std::const_pointer_cast<TextureImage>(res.value);
            mut->sourcePath = AssetPaths::pathToUtf8(path);
        }
        return res;
    } catch (const std::bad_alloc &) {
        return LoadResult<TextureImagePtr>::failure("Out of memory reading image: " +
                                                    AssetPaths::pathToUtf8(path));
    }
}
} // namespace

LoadResult<TextureImagePtr> TextureLoader::loadAlbedo(const std::filesystem::path &path,
                                                      bool flipY) {
    return decodeFile(path, true, flipY);
}
LoadResult<TextureImagePtr> TextureLoader::loadLinear(const std::filesystem::path &path,
                                                      bool flipY) {
    return decodeFile(path, false, flipY);
}
LoadResult<TextureImagePtr> TextureLoader::loadAlbedoMemory(std::span<const std::uint8_t> bytes,
                                                            bool flipY) {
    return decodeMemory(bytes, true, flipY);
}
LoadResult<TextureImagePtr> TextureLoader::loadLinearMemory(std::span<const std::uint8_t> bytes,
                                                            bool flipY) {
    return decodeMemory(bytes, false, flipY);
}
LoadResult<HdrImagePtr> TextureLoader::loadHdr(const std::filesystem::path &path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return LoadResult<HdrImagePtr>::failure("Could not open HDR image: " +
                                                AssetPaths::pathToUtf8(path));
    auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz == 0 || fsz > kMaxImageFileBytes || fsz > std::size_t(INT_MAX))
        return LoadResult<HdrImagePtr>::failure("Invalid HDR file size: " +
                                                AssetPaths::pathToUtf8(path));
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return LoadResult<HdrImagePtr>::failure("Could not open HDR image: " +
                                                AssetPaths::pathToUtf8(path));
    try {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fsz));
        if (!in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(fsz)))
            return LoadResult<HdrImagePtr>::failure("Could not read HDR image: " +
                                                    AssetPaths::pathToUtf8(path));
        int infoW = 0, infoH = 0, infoComp = 0;
        if (stbi_info_from_memory(bytes.data(), int(bytes.size()), &infoW, &infoH, &infoComp)) {
            if (infoW <= 0 || infoH <= 0 || infoW > STBI_MAX_DIMENSIONS ||
                infoH > STBI_MAX_DIMENSIONS ||
                std::uint64_t(infoW) * std::uint64_t(infoH) > kMaxImagePixels) {
                return LoadResult<HdrImagePtr>::failure("HDR image dimensions exceed safety budget");
            }
        }
        stbi_set_flip_vertically_on_load_thread(0);
        int w = 0, h = 0, comp = 0;
        std::unique_ptr<float, decltype(&stbi_image_free)> raw(
            stbi_loadf_from_memory(bytes.data(), int(bytes.size()), &w, &h, &comp, 3),
            &stbi_image_free);
        if (!raw || w <= 0 || h <= 0 ||
            std::uint64_t(w) * std::uint64_t(h) > kMaxImagePixels) {
            const char *reason = stbi_failure_reason();
            return LoadResult<HdrImagePtr>::failure(reason ? reason : "Failed to decode HDR image");
        }
        auto img = std::make_shared<HdrImage>();
        img->width = unsigned(w);
        img->height = unsigned(h);
        img->pixels.resize(std::size_t(w) * std::size_t(h) * 3);
        std::memcpy(img->pixels.data(), raw.get(), img->pixels.size() * sizeof(float));
        return LoadResult<HdrImagePtr>::success(std::move(img));
    } catch (const std::bad_alloc &) {
        return LoadResult<HdrImagePtr>::failure("Out of memory decoding HDR image");
    }
}
TextureImagePtr TextureLoader::swizzleGltfMetallicRoughness(const TextureImagePtr &src) {
    if (!src || !src->valid())
        return {};
    auto out = std::make_shared<TextureImage>();
    out->width = src->width;
    out->height = src->height;
    out->srgb = false;
    out->topDown = src->topDown;
    out->sourcePath = src->sourcePath;
    out->pixels.resize(src->pixels.size());
    for (std::size_t i = 0; i < src->pixels.size(); i += 4) {
        out->pixels[i] = src->pixels[i + 1];     // R = glTF G (roughness)
        out->pixels[i + 1] = src->pixels[i + 2]; // G = glTF B (metallic)
        out->pixels[i + 2] = 255;
        out->pixels[i + 3] = 255;
    }
    return out;
}
} // namespace sos
