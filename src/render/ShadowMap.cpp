#include "render/ShadowMap.hpp"
#include <algorithm>
#include <stdexcept>
namespace sos {
ShadowMap::ShadowMap(GlFunctions &api, GLsizei resolution, int cascadeCount) : gl(api) {
    resize(resolution, cascadeCount);
}
ShadowMap::~ShadowMap() { release(); }
void ShadowMap::release() {
    for (int i = 0; i < maxCascades; ++i) {
        if (framebuffers[i])
            gl.DeleteFramebuffers(1, &framebuffers[i]);
        if (textures[i])
            glDeleteTextures(1, &textures[i]);
        framebuffers[i] = textures[i] = 0;
    }
    res = 0;
    cascades = 0;
}
bool ShadowMap::resize(GLsizei resolution, int cascadeCount) {
    resolution = std::clamp(resolution, GLsizei(256), GLsizei(4096));
    cascadeCount = std::clamp(cascadeCount, 1, maxCascades);
    if (resolution == res && cascadeCount == cascades && framebuffers[0])
        return false;
    release();

    GLint draw, read, bound;
    glGetIntegerv(DrawFramebufferBinding, &draw);
    glGetIntegerv(ReadFramebufferBinding, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);

    for (int i = 0; i < cascadeCount; ++i) {
        glGenTextures(1, &textures[i]);
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, DepthComponent24, resolution, resolution, 0,
                     GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);

        gl.GenFramebuffers(1, &framebuffers[i]);
        gl.BindFramebuffer(FramebufferTarget, framebuffers[i]);
        gl.FramebufferTexture2D(FramebufferTarget, DepthAttachment, GL_TEXTURE_2D, textures[i], 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        if (gl.CheckFramebufferStatus(FramebufferTarget) != FramebufferComplete) {
            gl.BindFramebuffer(DrawFramebuffer, GLuint(draw));
            gl.BindFramebuffer(ReadFramebuffer, GLuint(read));
            glBindTexture(GL_TEXTURE_2D, GLuint(bound));
            release();
            throw std::runtime_error("Sun depth framebuffer incomplete");
        }
    }

    gl.BindFramebuffer(DrawFramebuffer, GLuint(draw));
    gl.BindFramebuffer(ReadFramebuffer, GLuint(read));
    glBindTexture(GL_TEXTURE_2D, GLuint(bound));
    res = resolution;
    cascades = cascadeCount;
    return true;
}
void ShadowMap::begin(int cascade) const {
    int i = std::clamp(cascade, 0, cascades - 1);
    gl.BindFramebuffer(DrawFramebuffer, framebuffers[i]);
    glViewport(0, 0, res, res);
    glClear(GL_DEPTH_BUFFER_BIT);
}
void ShadowMap::sample(int cascade, GLenum textureUnit) const {
    int i = std::clamp(cascade, 0, cascades - 1);
    gl.ActiveTexture(textureUnit);
    glBindTexture(GL_TEXTURE_2D, textures[i]);
}
} // namespace sos
