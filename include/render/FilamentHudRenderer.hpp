#pragma once
#include "game/HudCanvas.hpp"
#include "render/FrameSize.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace filament {
class Engine;
class Material;
class MaterialInstance;
class Scene;
class Texture;
class VertexBuffer;
class IndexBuffer;
class View;
} // namespace filament

namespace utils {
class Entity;
}

namespace sos {

/// Filament-backed 2D UI & HUD renderer for native SOS UI v2 (Vulkan / Metal / OpenGL).
/// Renders HudCanvas items (rects, SDF rounded rects, gradients, shadows, radial arcs,
/// 9-slice images, TrueType FontAsset with kerning & pixel-snapping, and scissor clips).
class FilamentHudRenderer {
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    FilamentHudRenderer(filament::Engine &engine, const std::string &materialPath);
    ~FilamentHudRenderer();
    FilamentHudRenderer(const FilamentHudRenderer &) = delete;
    FilamentHudRenderer &operator=(const FilamentHudRenderer &) = delete;

    void bindExternalTexture(std::uint32_t slotId, filament::Texture *tex);
    void clearExternalTextures();

    /// Renders `canvas` into `overlayView` covering `hostFrame`.
    void draw(filament::View &overlayView, const HudCanvas &canvas, const FrameSize &hostFrame);

    /// Renders a virtual-resolution `canvas` strictly sandboxed inside a destination window rect.
    void drawInRect(filament::View &overlayView, const HudCanvas &canvas, PixelSize virtualFrame,
                    float dstX, float dstY, float dstW, float dstH, const FrameSize &hostFrame);

    void clear();
};

} // namespace sos
