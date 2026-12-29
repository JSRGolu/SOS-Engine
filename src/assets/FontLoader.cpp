#include "assets/FontAsset.hpp"
#include "assets/AssetPaths.hpp"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb/stb_truetype.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <new>

namespace sos {
namespace {

constexpr std::size_t kMaxFontFileBytes = 32ull * 1024ull * 1024ull;
constexpr unsigned kMaxAtlasDim = 2048u;
std::atomic<std::uint64_t> gNextFontId{1};

LoadResult<FontAssetPtr> bakeFont(std::span<const std::uint8_t> bytes, float requestedPixelSize) {
    if (bytes.empty())
        return LoadResult<FontAssetPtr>::failure("Empty font buffer");
    if (bytes.size() > kMaxFontFileBytes)
        return LoadResult<FontAssetPtr>::failure("Font buffer exceeds 32 MiB safety budget");
    if (!std::isfinite(requestedPixelSize))
        requestedPixelSize = 20.f;
    const float pixelSize = std::clamp(requestedPixelSize, 8.f, 128.f);

    const int fontOffset = stbtt_GetFontOffsetForIndex(bytes.data(), 0);
    if (fontOffset < 0)
        return LoadResult<FontAssetPtr>::failure("Invalid or unsupported TTF/OTF font data");

    stbtt_fontinfo info{};
    if (!stbtt_InitFont(&info, bytes.data(), fontOffset))
        return LoadResult<FontAssetPtr>::failure("Failed to initialize TrueType font tables");

    // 2x oversampling up to 48px keeps text crisp on Retina/HiDPI displays without blowing atlas size.
    const float oversample = pixelSize <= 48.f ? 2.f : 1.f;
    const float bakeHeight = pixelSize * oversample;
    const float scale = stbtt_ScaleForPixelHeight(&info, bakeHeight);
    if (!std::isfinite(scale) || scale <= 0.f)
        return LoadResult<FontAssetPtr>::failure("Invalid font scale metrics");

    int rawAscent = 0, rawDescent = 0, rawLineGap = 0;
    stbtt_GetFontVMetrics(&info, &rawAscent, &rawDescent, &rawLineGap);

    struct BakedGlyph {
        int w = 0, h = 0, xOff = 0, yOff = 0;
        float advance = 0.f;
        std::vector<std::uint8_t> bitmap;
    };
    std::array<BakedGlyph, 95> baked{};

    for (int i = 0; i < 95; ++i) {
        const int codepoint = 0x20 + i;
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&info, codepoint, &adv, &lsb);
        baked[std::size_t(i)].advance = (float(adv) * scale) / oversample;

        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBitmapBox(&info, codepoint, scale, scale, &x0, &y0, &x1, &y1);
        const int gw = std::max(0, x1 - x0);
        const int gh = std::max(0, y1 - y0);
        if (gw > 0 && gh > 0 && gw <= 512 && gh <= 512) {
            baked[std::size_t(i)].w = gw;
            baked[std::size_t(i)].h = gh;
            baked[std::size_t(i)].xOff = x0;
            baked[std::size_t(i)].yOff = y0;
            baked[std::size_t(i)].bitmap.resize(std::size_t(gw) * std::size_t(gh), 0);
            stbtt_MakeCodepointBitmap(&info, baked[std::size_t(i)].bitmap.data(), gw, gh, gw, scale,
                                      scale, codepoint);
        }
    }

    // Shelf-pack glyphs with 2px padding into the smallest power-of-two square up to 2048x2048.
    constexpr unsigned kPad = 2u;
    unsigned atlasDim = 256u;
    std::array<std::pair<unsigned, unsigned>, 95> placements{};
    bool packed = false;
    while (atlasDim <= kMaxAtlasDim) {
        unsigned penX = kPad, penY = kPad, rowH = 0;
        bool fits = true;
        for (std::size_t i = 0; i < 95; ++i) {
            const unsigned gw = unsigned(baked[i].w);
            const unsigned gh = unsigned(baked[i].h);
            if (gw == 0 || gh == 0) {
                placements[i] = {0u, 0u};
                continue;
            }
            if (penX + gw + kPad > atlasDim) {
                penX = kPad;
                penY += rowH + kPad;
                rowH = 0;
            }
            if (penY + gh + kPad > atlasDim || penX + gw + kPad > atlasDim) {
                fits = false;
                break;
            }
            placements[i] = {penX, penY};
            penX += gw + kPad;
            rowH = std::max(rowH, gh);
        }
        if (fits) {
            packed = true;
            break;
        }
        atlasDim *= 2u;
    }

    if (!packed)
        return LoadResult<FontAssetPtr>::failure("Font glyphs exceed 2048x2048 atlas budget");

    try {
        auto asset = std::make_shared<FontAsset>();
        asset->cacheId = gNextFontId.fetch_add(1, std::memory_order_relaxed);
        asset->pixelSize = pixelSize;
        asset->ascent = (float(rawAscent) * scale) / oversample;
        asset->descent = (float(rawDescent) * scale) / oversample;
        const float rawLine = float(rawAscent - rawDescent + rawLineGap) * scale / oversample;
        asset->lineHeight = std::max(pixelSize, rawLine);
        asset->atlasWidth = atlasDim;
        asset->atlasHeight = atlasDim;
        asset->atlasAlpha.assign(std::size_t(atlasDim) * std::size_t(atlasDim), 0);

        const float invDim = 1.f / float(atlasDim);
        for (std::size_t i = 0; i < 95; ++i) {
            auto &g = asset->glyphs[i];
            g.advance = baked[i].advance;
            g.valid = true;
            const unsigned gw = unsigned(baked[i].w);
            const unsigned gh = unsigned(baked[i].h);
            if (gw > 0 && gh > 0) {
                const auto [px, py] = placements[i];
                for (unsigned row = 0; row < gh; ++row) {
                    const std::size_t dstOff = std::size_t(py + row) * atlasDim + px;
                    const std::size_t srcOff = std::size_t(row) * gw;
                    std::copy_n(baked[i].bitmap.data() + srcOff, gw,
                                asset->atlasAlpha.data() + dstOff);
                }
                g.u0 = float(px) * invDim;
                g.v0 = float(py) * invDim;
                g.u1 = float(px + gw) * invDim;
                g.v1 = float(py + gh) * invDim;
                g.xOff = float(baked[i].xOff) / oversample;
                g.yOff = float(baked[i].yOff) / oversample;
                g.width = float(gw) / oversample;
                g.height = float(gh) / oversample;
            }
        }
        for (int p = 0; p < 95; ++p) {
            for (int c = 0; c < 95; ++c) {
                int kern = stbtt_GetCodepointKernAdvance(&info, 0x20 + p, 0x20 + c);
                asset->kerningTable[std::size_t(p) * 95 + std::size_t(c)] =
                    (float(kern) * scale) / oversample;
            }
        }
        return LoadResult<FontAssetPtr>::success(std::move(asset));
    } catch (const std::bad_alloc &) {
        return LoadResult<FontAssetPtr>::failure("Out of memory baking font atlas");
    }
}

} // namespace

LoadResult<FontAssetPtr> FontLoader::loadMemory(std::span<const std::uint8_t> bytes,
                                                float pixelSize) {
    return bakeFont(bytes, pixelSize);
}

LoadResult<FontAssetPtr> FontLoader::load(const std::filesystem::path &path, float pixelSize) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return LoadResult<FontAssetPtr>::failure("Could not open font: " +
                                                 AssetPaths::pathToUtf8(path));
    auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz == 0)
        return LoadResult<FontAssetPtr>::failure("Empty font file: " +
                                                 AssetPaths::pathToUtf8(path));
    if (fsz > kMaxFontFileBytes)
        return LoadResult<FontAssetPtr>::failure("Font file exceeds 32 MiB limit: " +
                                                 AssetPaths::pathToUtf8(path));
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return LoadResult<FontAssetPtr>::failure("Could not open font: " +
                                                 AssetPaths::pathToUtf8(path));
    try {
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fsz));
        if (!in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(fsz)))
            return LoadResult<FontAssetPtr>::failure("Could not read font: " +
                                                     AssetPaths::pathToUtf8(path));
        auto res = bakeFont(bytes, pixelSize);
        if (res && res.value) {
            auto mut = std::const_pointer_cast<FontAsset>(res.value);
            mut->sourcePath = AssetPaths::pathToUtf8(path);
        }
        return res;
    } catch (const std::bad_alloc &) {
        return LoadResult<FontAssetPtr>::failure("Out of memory reading font: " +
                                                 AssetPaths::pathToUtf8(path));
    }
}

} // namespace sos
