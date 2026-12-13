#pragma once
#include "assets/FontAsset.hpp"
#include "core/Math.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace sos {

enum class UiIcon : std::uint8_t {
    Check = 0,
    Cross,
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    ChevronDown,
    Speaker,
    Gear
};

enum class TextAlign : std::uint8_t { Start = 0, Center, End };

enum class HudItemKind : std::uint8_t {
    Rect = 0,
    RoundedRect,
    Text,
    Icon,
    Line,
    PushClip,
    PopClip,
    Image,
    Circle,
    RadialArc,
    GradientRect,
    ShadowRect,
    ExternalTexture
};

/// Screen-space drawing commands collected each frame. Coordinates are window units from top-left.
/// Layer 0 commands append directly to `items` (preserving M4 compatibility); higher/lower Z-layers
/// (`pushLayer(z)` / `popLayer()`) append to `overlayLayers[z]` and flush in ascending Z-order.
class HudCanvas {
  public:
    struct Item {
        HudItemKind kind = HudItemKind::Rect;
        float x = 0, y = 0, w = 0, h = 0, scale = 0;
        Vec3 color{1, 1, 1};
        float alpha = 1.f;
        float radius = 0.f;
        float borderWidth = 0.f;
        Vec3 borderColor{1, 1, 1};
        float borderAlpha = 0.f;
        UiIcon iconId = UiIcon::Check;
        std::string label;

        // UI v2 extensions:
        TextureImagePtr texture;
        FontAssetPtr font;
        float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f; // UV sub-rect, or arc/shadow parameters
        Vec3 color2{1, 1, 1};
        float alpha2 = 1.f;
        bool horizontal = false;
        std::uint32_t externalSlot = 0; // Non-owning external GPU texture slot (e.g. docked viewport)
    };

    std::vector<Item> items;                    // Layer 0 draw commands
    std::map<int, std::vector<Item>> overlayLayers; // Non-zero Z-order draw layers

    void pushLayer(int zOrder);
    void popLayer();
    int activeLayer() const { return layerStack_.empty() ? 0 : layerStack_.back(); }

    static float measureTextWidth(std::string_view value, float scale,
                                  const FontAssetPtr &font = {});
    static float measureTextHeight(float scale, const FontAssetPtr &font = {});
    static std::vector<std::string> wrapText(std::string_view value, float maxWidth, float scale,
                                             const FontAssetPtr &font = {});

    void text(float x, float y, std::string value, float scale = 2.f, Vec3 color = {1, 1, 1},
              float alpha = 1.f, FontAssetPtr font = {});
    void textAligned(float x, float y, float w, float h, std::string value, float scale,
                     Vec3 color = {1, 1, 1}, TextAlign hAlign = TextAlign::Start,
                     TextAlign vAlign = TextAlign::Center, float alpha = 1.f,
                     FontAssetPtr font = {});
    float textWrapped(float x, float y, float maxWidth, std::string_view value, float scale = 1.3f,
                      Vec3 color = {1, 1, 1}, float alpha = 1.f, FontAssetPtr font = {},
                      float lineSpacing = 4.f);
    void rect(float x, float y, float w, float h, Vec3 color, float alpha = 1.f);
    void roundedRect(float x, float y, float w, float h, Vec3 color, float alpha = 1.f,
                     float radius = 6.f, float borderWidth = 0.f, Vec3 borderColor = {1, 1, 1},
                     float borderAlpha = 0.f);
    void panel(float x, float y, float w, float h, std::string title = {},
               Vec3 bg = {.07, .085, .10}, float alpha = .86f, Vec3 accent = {.96, .68, .30},
               FontAssetPtr font = {}, float fontScale = 1.f);
    void bar(float x, float y, float w, float h, double fraction, Vec3 color, float alpha = 1.f);
    void crosshair(float x, float y, float alpha = 1.f);
    void icon(float x, float y, UiIcon id, float scale = 2.f, Vec3 color = {1, 1, 1},
              float alpha = 1.f);
    void line(float x0, float y0, float x1, float y1, float thickness, Vec3 color,
              float alpha = 1.f);

    // UI v2 primitives:
    void image(float x, float y, float w, float h, TextureImagePtr texture, Vec3 tint = {1, 1, 1},
               float alpha = 1.f, float radius = 0.f, float u0 = 0.f, float v0 = 0.f,
               float u1 = 1.f, float v1 = 1.f);
    void nineSlice(float x, float y, float w, float h, TextureImagePtr texture, float leftPx,
                   float topPx, float rightPx, float bottomPx, Vec3 tint = {1, 1, 1},
                   float alpha = 1.f);
    void circle(float cx, float cy, float radius, Vec3 color, float alpha = 1.f,
                float borderWidth = 0.f, Vec3 borderColor = {1, 1, 1}, float borderAlpha = 0.f);
    /// Angles are radians clockwise from 12 o'clock (0 = top, pi/2 = right).
    void radialArc(float cx, float cy, float outerRadius, float innerRadius, float startAngleRad,
                   float sweepAngleRad, Vec3 color, float alpha = 1.f);
    void gradientRect(float x, float y, float w, float h, Vec3 colorA, float alphaA, Vec3 colorB,
                      float alphaB, bool horizontal = false, float radius = 0.f);
    void shadowRect(float x, float y, float w, float h, float radius = 6.f, float blur = 12.f,
                    float alpha = 0.35f, Vec3 color = {0, 0, 0});
    /// Draws a host-bound external GPU texture (e.g. offscreen 3D viewport) bound via HudOverlay::bindExternalTexture.
    void externalTexture(float x, float y, float w, float h, std::uint32_t slotId,
                         float radius = 0.f, float u0 = 0.f, float v0 = 0.f, float u1 = 1.f,
                         float v1 = 1.f);

    void pushClip(float x, float y, float w, float h);
    void popClip();

  private:
    std::vector<int> layerStack_;
    std::vector<Item> &activeItems() {
        int z = activeLayer();
        return z == 0 ? items : overlayLayers[z];
    }
};

} // namespace sos
