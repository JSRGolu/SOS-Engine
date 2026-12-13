#pragma once
#include "assets/LoadResult.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace starta {

struct GlyphMetrics {
    float u0 = 0.f, v0 = 0.f, u1 = 0.f, v1 = 0.f; // Normalized top-down atlas UVs
    float xOff = 0.f, yOff = 0.f;                 // Offset from baseline (yOff down-positive)
    float width = 0.f, height = 0.f;              // Logical quad size in window units at scale = 1
    float advance = 0.f;                          // Horizontal cursor advance at scale = 1
    bool valid = false;
};

/// Immutable CPU-baked TrueType/OpenType font atlas (pure StartaCore, zero OpenGL dependency).
/// Supports printable ASCII (0x20..0x7E) with antialiased R8 bitmap glyphs and headless layout math.
struct FontAsset {
    std::uint64_t cacheId = 0;
    float pixelSize = 20.f;
    float ascent = 16.f;
    float descent = -4.f;
    float lineHeight = 22.f;
    unsigned atlasWidth = 0;
    unsigned atlasHeight = 0;
    std::vector<std::uint8_t> atlasAlpha; // R8 row-major top-down alpha bitmap
    std::array<GlyphMetrics, 95> glyphs{}; // Printable ASCII 0x20..0x7E

    bool valid() const {
        return cacheId != 0 && atlasWidth > 0 && atlasHeight > 0 && atlasWidth <= 2048u &&
               atlasHeight <= 2048u &&
               atlasAlpha.size() == std::size_t(atlasWidth) * std::size_t(atlasHeight);
    }

    const GlyphMetrics *glyph(char ch) const {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x20 || uc > 0x7E)
            return nullptr;
        const auto &g = glyphs[std::size_t(uc - 0x20)];
        return g.valid ? &g : nullptr;
    }

    float measureWidth(std::string_view text, float scale = 1.f) const {
        if (text.empty() || scale <= 0.f)
            return 0.f;
        float w = 0.f;
        for (char c : text) {
            if (const auto *g = glyph(c))
                w += g->advance * scale;
            else if (const auto *sp = glyph(' '))
                w += sp->advance * scale;
            else
                w += pixelSize * 0.5f * scale;
        }
        return w;
    }

    float measureHeight(float scale = 1.f) const {
        return scale > 0.f ? lineHeight * scale : 0.f;
    }
};

using FontAssetPtr = std::shared_ptr<const FontAsset>;

/// Zero-dependency TrueType/OpenType (.ttf / .otf) loader & glyph-atlas baker (pure StartaCore).
class FontLoader {
  public:
    static LoadResult<FontAssetPtr> load(const std::filesystem::path &path,
                                         float pixelSize = 20.f);
    static LoadResult<FontAssetPtr> loadMemory(std::span<const std::uint8_t> bytes,
                                               float pixelSize = 20.f);
};

} // namespace starta
