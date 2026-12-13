#pragma once
#include "render/FrameSize.hpp"
#include "render/GlFunctions.hpp"
#include "render/GpuMesh.hpp"
#include "render/PostSettings.hpp"
#include "render/Projection.hpp"
#include "render/RenderTarget.hpp"
#include "render/ShaderProgram.hpp"
namespace sos {
/// Fullscreen post-processing and display presentation pass.
/// Runs optional half-res SSAO, optional half-res bloom, exposure, tone mapping,
/// single-point sRGB display encoding, optional FXAA, and upscaling to drawable size.
class PresentPass {
    struct Surface {
        GLuint fbo = 0, tex = 0;
        PixelSize size;
        bool hdr = false;
    };
    GlFunctions &gl;
    GpuMesh fullscreen;
    ShaderProgram composite, fxaaProg, bloomExtract, bloomBlur, aoProg, aoBlur;
    Surface ldrSurface, displaySurface, bloomA, bloomB, aoA, aoB;
    void ensureSurface(Surface &, PixelSize, bool hdr);
    void releaseSurface(Surface &);

  public:
    explicit PresentPass(GlFunctions &);
    ~PresentPass();
    PresentPass(const PresentPass &) = delete;
    PresentPass &operator=(const PresentPass &) = delete;
    /// Presents a resolved linear HDR RenderTarget into `destination` at `frame.drawable` pixels.
    void run(const RenderTarget &source, GLuint destination, const FrameSize &frame,
             const Projection &projection, const PostSettings &post, bool fxaa);
    /// Presents into an owned offscreen RGBA8 texture (display-encoded, alpha = 1.0) and returns its GL handle.
    GLuint runToTexture(const RenderTarget &source, const FrameSize &frame,
                        const Projection &projection, const PostSettings &post, bool fxaa);
    /// Releases the offscreen texture allocated by runToTexture().
    void releaseOutput();
    /// GPU memory held by optional post-processing surfaces (bloom / AO / FXAA intermediate).
    std::size_t bytes() const;
};
} // namespace sos
