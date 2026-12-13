#pragma once
#include "render/FrameSize.hpp"
#include "render/GlFunctions.hpp"
namespace sos {
/// An off-screen color + depth framebuffer owned by the current graphics context.
/// Supports linear HDR (RGBA16F) and hardware MSAA (resolved into single-sample textures).
class RenderTarget {
    GlFunctions &gl;
    GLuint framebuffer = 0, color = 0, depth = 0;
    GLuint msFramebuffer = 0, msColor = 0, msDepth = 0;
    PixelSize extent;
    int sampleCount = 1;
    bool hdrFormat = false;
    unsigned generations = 0;
    void release();

  public:
    explicit RenderTarget(GlFunctions &);
    ~RenderTarget();
    RenderTarget(const RenderTarget &) = delete;
    RenderTarget &operator=(const RenderTarget &) = delete;
    /// Maximum MSAA sample count reported by the active OpenGL context.
    static int maxSupportedSamples();
    /// Reallocates only when size, sample count or HDR mode changes; old objects are deleted first.
    /// Returns true when storage was (re)created. An empty size releases everything.
    bool resize(PixelSize size, int requestedSamples = 1, bool hdr = false);
    /// Binds the draw target (multisampled when activeSamples() > 1) and sets its viewport.
    void bind() const;
    /// Resolves multisampled color (and optionally depth) into the single-sample textures.
    /// No-op when activeSamples() == 1.
    void resolve(bool resolveDepth = false) const;
    /// Copies the resolved color image into `destination`, filtering when the sizes differ.
    void present(GLuint destination, PixelSize destinationSize) const;
    PixelSize size() const { return extent; }
    int activeSamples() const { return sampleCount; }
    bool isHdr() const { return hdrFormat; }
    unsigned generation() const { return generations; }
    GLuint colorTexture() const { return color; }
    GLuint depthTexture() const { return depth; }
    /// Approximate GPU memory across single-sample and multisampled attachments.
    std::size_t bytes() const;
};
} // namespace sos
