#include "render/RenderTarget.hpp"
#include <algorithm>
#include <stdexcept>
namespace sos {
RenderTarget::RenderTarget(GlFunctions &api) : gl(api) {}
RenderTarget::~RenderTarget() { release(); }
int RenderTarget::maxSupportedSamples() {
    GLint maxSamples = 1;
    glGetIntegerv(MaxSamples, &maxSamples);
    return std::max(1, int(maxSamples));
}
void RenderTarget::release() {
    if (msFramebuffer)
        gl.DeleteFramebuffers(1, &msFramebuffer);
    if (msColor)
        gl.DeleteRenderbuffers(1, &msColor);
    if (msDepth)
        gl.DeleteRenderbuffers(1, &msDepth);
    if (framebuffer)
        gl.DeleteFramebuffers(1, &framebuffer);
    if (color)
        glDeleteTextures(1, &color);
    if (depth)
        glDeleteTextures(1, &depth);
    framebuffer = color = depth = 0;
    msFramebuffer = msColor = msDepth = 0;
    extent = {};
    sampleCount = 1;
    hdrFormat = false;
}
bool RenderTarget::resize(PixelSize size, int requestedSamples, bool hdr) {
    int clampedSamples = std::clamp(requestedSamples, 1, maxSupportedSamples());
    if (clampedSamples >= 4)
        clampedSamples = 4;
    else if (clampedSamples >= 2)
        clampedSamples = 2;
    else
        clampedSamples = 1;
    if (size == extent && clampedSamples == sampleCount && hdr == hdrFormat &&
        (framebuffer || size.empty()))
        return false;
    release();
    if (size.empty())
        return true;

    GLint draw, read, texture, renderbuffer;
    glGetIntegerv(DrawFramebufferBinding, &draw);
    glGetIntegerv(ReadFramebufferBinding, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGetIntegerv(RenderbufferBinding, &renderbuffer);

    const GLenum colorInternal = hdr ? Rgba16F : GL_RGBA8;
    const GLenum colorType = hdr ? HalfFloat : GL_UNSIGNED_BYTE;

    glGenTextures(1, &color);
    glBindTexture(GL_TEXTURE_2D, color);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(colorInternal), GLsizei(size.x), GLsizei(size.y), 0,
                 GL_RGBA, colorType, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);

    glGenTextures(1, &depth);
    glBindTexture(GL_TEXTURE_2D, depth);
    glTexImage2D(GL_TEXTURE_2D, 0, DepthComponent24, GLsizei(size.x), GLsizei(size.y), 0,
                 GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);

    gl.GenFramebuffers(1, &framebuffer);
    gl.BindFramebuffer(FramebufferTarget, framebuffer);
    gl.FramebufferTexture2D(FramebufferTarget, ColorAttachment0, GL_TEXTURE_2D, color, 0);
    gl.FramebufferTexture2D(FramebufferTarget, DepthAttachment, GL_TEXTURE_2D, depth, 0);
    auto status = gl.CheckFramebufferStatus(FramebufferTarget);

    if (status == FramebufferComplete && clampedSamples > 1) {
        auto tryMsaa = [&](int samples) -> bool {
            gl.GenRenderbuffers(1, &msColor);
            gl.BindRenderbuffer(RenderbufferTarget, msColor);
            gl.RenderbufferStorageMultisample(RenderbufferTarget, samples, colorInternal,
                                              GLsizei(size.x), GLsizei(size.y));

            gl.GenRenderbuffers(1, &msDepth);
            gl.BindRenderbuffer(RenderbufferTarget, msDepth);
            gl.RenderbufferStorageMultisample(RenderbufferTarget, samples, DepthComponent24,
                                              GLsizei(size.x), GLsizei(size.y));

            gl.GenFramebuffers(1, &msFramebuffer);
            gl.BindFramebuffer(FramebufferTarget, msFramebuffer);
            gl.FramebufferRenderbuffer(FramebufferTarget, ColorAttachment0, RenderbufferTarget,
                                         msColor);
            gl.FramebufferRenderbuffer(FramebufferTarget, DepthAttachment, RenderbufferTarget,
                                         msDepth);
            if (gl.CheckFramebufferStatus(FramebufferTarget) == FramebufferComplete)
                return true;
            gl.DeleteFramebuffers(1, &msFramebuffer);
            gl.DeleteRenderbuffers(1, &msColor);
            gl.DeleteRenderbuffers(1, &msDepth);
            msFramebuffer = msColor = msDepth = 0;
            return false;
        };

        // Gracefully fall back if driver rejects RGBA16F multisample renderbuffers.
        if (!tryMsaa(clampedSamples)) {
            if (clampedSamples > 2 && tryMsaa(2))
                clampedSamples = 2;
            else
                clampedSamples = 1;
        }
    }

    gl.BindFramebuffer(DrawFramebuffer, GLuint(draw));
    gl.BindFramebuffer(ReadFramebuffer, GLuint(read));
    glBindTexture(GL_TEXTURE_2D, GLuint(texture));
    gl.BindRenderbuffer(RenderbufferTarget, GLuint(renderbuffer));
    if (status != FramebufferComplete) {
        release();
        throw std::runtime_error("Scene framebuffer incomplete");
    }
    extent = size;
    sampleCount = clampedSamples;
    hdrFormat = hdr;
    ++generations;
    return true;
}
void RenderTarget::bind() const {
    gl.BindFramebuffer(DrawFramebuffer, msFramebuffer ? msFramebuffer : framebuffer);
    glViewport(0, 0, GLsizei(extent.x), GLsizei(extent.y));
}
void RenderTarget::resolve(bool resolveDepth) const {
    if (!msFramebuffer || !framebuffer)
        return;
    gl.BindFramebuffer(ReadFramebuffer, msFramebuffer);
    gl.BindFramebuffer(DrawFramebuffer, framebuffer);
    gl.BlitFramebuffer(0, 0, GLint(extent.x), GLint(extent.y), 0, 0, GLint(extent.x),
                       GLint(extent.y), GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (resolveDepth) {
        gl.BlitFramebuffer(0, 0, GLint(extent.x), GLint(extent.y), 0, 0, GLint(extent.x),
                           GLint(extent.y), GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    }
    gl.BindFramebuffer(ReadFramebuffer, framebuffer);
}
void RenderTarget::present(GLuint destination, PixelSize to) const {
    if (!framebuffer || to.empty())
        return;
    resolve(false);
    gl.BindFramebuffer(ReadFramebuffer, framebuffer);
    gl.BindFramebuffer(DrawFramebuffer, destination);
    bool same = to == extent;
    gl.BlitFramebuffer(0, 0, GLint(extent.x), GLint(extent.y), 0, 0, GLint(to.x), GLint(to.y),
                       GL_COLOR_BUFFER_BIT, same ? GL_NEAREST : GL_LINEAR);
    gl.BindFramebuffer(ReadFramebuffer, destination);
}
std::size_t RenderTarget::bytes() const {
    std::size_t px = std::size_t(extent.x) * extent.y;
    std::size_t colorBpp = hdrFormat ? 8 : 4;
    std::size_t total = px * (colorBpp + 4); // Single-sample color + depth textures
    if (sampleCount > 1)
        total += px * (colorBpp + 4) * std::size_t(sampleCount);
    return total;
}
} // namespace sos
