#pragma once
#include "core/WorldState.hpp"
#include "game/HudCanvas.hpp"
#include "pcg/TemporalEngine.hpp"
#include "render/Camera.hpp"
#include "render/FrameSize.hpp"
#include "render/GlFunctions.hpp"
#include "render/SeedEditor.hpp"
#include "render/ShaderProgram.hpp"
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace sos {

/// Native-resolution OpenGL 3.3 Core 2D UI & HUD renderer supporting full-ASCII bitmap font,
/// TrueType FontAsset atlases, textured images/9-slice, analytical SDF rounded rects/circles/
/// radial arcs/gradients/drop shadows, Z-ordered overlay layers, and Retina-aware scissor clipping.
class HudOverlay {
    struct UiVertex {
        float x, y;
        float u, v;
        float r, g, b, a;
        float p0, p1, p2, p3;     // mode-dependent parameters
        float br, bg, bb, ba;     // border RGBA
        float lx, ly, mode, flag; // local SDF coords, mode (0..5), auxiliary flag
    };
    struct ClipRect {
        float x = 0, y = 0, w = 0, h = 0;
    };
    struct Batch {
        GLint first = 0;
        GLsizei count = 0;
        bool clipped = false;
        ClipRect clip{};
        GLuint texture = 0;
    };
    struct CachedImageTex {
        GLuint handle = 0;
        std::weak_ptr<const TextureImage> ref;
    };
    struct CachedFontTex {
        GLuint handle = 0;
        std::weak_ptr<const FontAsset> ref;
    };

    GlFunctions &gl;
    std::vector<Subscription> connections;
    Seeds seeds;
    unsigned epoch = 0;
    int chunks = 0;

    ShaderProgram program;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint fontAtlas = 0;
    GLuint activeTex = 0;

    std::unordered_map<const TextureImage *, CachedImageTex> imageCache;
    std::unordered_map<std::uint64_t, CachedFontTex> fontCache;
    std::unordered_map<std::uint32_t, GLuint> externalTextures; // Non-owning GL handles

    std::vector<UiVertex> vertices;
    std::vector<Batch> batches;
    std::vector<ClipRect> clipStack;

    void buildFontAtlas();
    void pruneCaches();
    GLuint resolveImageTexture(const TextureImagePtr &tex);
    GLuint resolveFontTexture(const FontAssetPtr &font);
    void useTexture(GLuint tex);
    void beginBatch();
    void pushQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                  float lx0, float ly0, float lx1, float ly1, Vec3 color, float alpha, float p0,
                  float p1, float p2, float p3, float mode, float flag = 0.f,
                  Vec3 borderColor = {}, float borderAlpha = 0.f);
    void rect(float x, float y, float w, float h, Vec3 color, float alpha = 1.f);
    void roundedRect(float x, float y, float w, float h, Vec3 color, float alpha, float radius,
                     float borderWidth, Vec3 borderColor, float borderAlpha);
    void gradientRect(float x, float y, float w, float h, Vec3 colorA, float alphaA, Vec3 colorB,
                      float alphaB, bool horizontal, float radius);
    void shadowRect(float x, float y, float w, float h, float radius, float blur, float alpha,
                    Vec3 color);
    void radialArc(float cx, float cy, float outerR, float innerR, float startAngle,
                   float sweepAngle, Vec3 color, float alpha);
    void imageQuad(float x, float y, float w, float h, const TextureImagePtr &tex, Vec3 tint,
                   float alpha, float radius, float u0, float v0, float u1, float v1);
    void externalTextureQuad(float x, float y, float w, float h, std::uint32_t slotId, float radius,
                             float u0, float v0, float u1, float v1);
    void line(float x0, float y0, float x1, float y1, float thickness, Vec3 color, float alpha);
    void glyphQuad(float x, float y, int slot, float scale, Vec3 color, float alpha);
    void text(float x, float y, const std::string &, float scale, Vec3 color, float alpha,
              const FontAssetPtr &font);
    void emitItems(const std::vector<HudCanvas::Item> &list);
    void flush(const FrameSize &);

  public:
    explicit HudOverlay(GlFunctions &);
    ~HudOverlay();
    HudOverlay(const HudOverlay &) = delete;
    HudOverlay &operator=(const HudOverlay &) = delete;

    /// Binds a non-owning external OpenGL 2D texture handle (e.g. PresentPass::runToTexture) to a slot.
    void bindExternalTexture(std::uint32_t slotId, GLuint glHandle);
    void clearExternalTextures();

    /// Canvas coordinates are in window units; width and height are both window and pixel size.
    void draw(const HudCanvas &, unsigned width, unsigned height);
    /// Draws at frame.drawable pixels into the bound framebuffer, laid out in window units.
    void draw(const HudCanvas &, const FrameSize &);
    /// Draws a virtual-resolution HudCanvas strictly sandboxed inside a destination window rect.
    void drawInRect(const HudCanvas &canvas, PixelSize virtualFrame, float dstX, float dstY,
                    float dstW, float dstH, const FrameSize &hostFrame);
    void observe(WorldState &, TemporalEngine &);
    void draw(unsigned width, unsigned height, const Camera &, int fps, bool captured, bool flying,
              const char *biome, const SeedEditor &);
};

} // namespace sos
