#include "render/SkyProbe.hpp"
#include <array>
#include <cmath>
#include <stdexcept>
namespace sos {
namespace {
struct CubeBasis {
    Vec3 forward, right;
};
// Standard OpenGL cubemap face directions (+X, -X, +Y, -Y, +Z, -Z) with OpenGL's left-handed
// cubemap face convention (up = -Y for side faces) so sampling reflect(-V, N) matches world space.
constexpr std::array<CubeBasis, 6> faceBases{{
    {{1, 0, 0}, {0, 0, -1}},  // +X: right = -Z, cross(right, forward) = -Y
    {{-1, 0, 0}, {0, 0, 1}},  // -X: right = +Z, cross(right, forward) = -Y
    {{0, 1, 0}, {1, 0, 0}},   // +Y: right = +X, cross(right, forward) = +Z
    {{0, -1, 0}, {1, 0, 0}},  // -Y: right = +X, cross(right, forward) = -Z
    {{0, 0, 1}, {1, 0, 0}},   // +Z: right = +X, cross(right, forward) = -Y
    {{0, 0, -1}, {-1, 0, 0}}, // -Z: right = -X, cross(right, forward) = -Y
}};
bool approx(Vec3 a, Vec3 b) { return length(a - b) < 1e-5; }
} // namespace

SkyProbe::SkyProbe(GlFunctions &api, GLsizei faceSize) : gl(api), size(faceSize) {
    GLint draw, read, boundCube, boundRb;
    glGetIntegerv(DrawFramebufferBinding, &draw);
    glGetIntegerv(ReadFramebufferBinding, &read);
    glGetIntegerv(0x8514, &boundCube); // GL_TEXTURE_BINDING_CUBE_MAP
    glGetIntegerv(RenderbufferBinding, &boundRb);

    glEnable(TextureCubeMapSeamless);
    glGenTextures(1, &cubemap);
    glBindTexture(TextureCubeMap, cubemap);
    for (int f = 0; f < 6; ++f) {
        glTexImage2D(TextureCubeMapPositiveX + GLenum(f), 0, GLint(Rgba16F), size, size, 0, GL_RGBA,
                     HalfFloat, nullptr);
    }
    glTexParameteri(TextureCubeMap, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(TextureCubeMap, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(TextureCubeMap, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(TextureCubeMap, GL_TEXTURE_WRAP_T, ClampToEdge);
    glTexParameteri(TextureCubeMap, 0x8072, ClampToEdge); // GL_TEXTURE_WRAP_R

    gl.GenRenderbuffers(1, &depth);
    gl.BindRenderbuffer(RenderbufferTarget, depth);
    gl.RenderbufferStorage(RenderbufferTarget, DepthComponent24, size, size);

    gl.GenFramebuffers(1, &framebuffer);
    gl.BindFramebuffer(FramebufferTarget, framebuffer);
    gl.FramebufferTexture2D(FramebufferTarget, ColorAttachment0, TextureCubeMapPositiveX, cubemap,
                            0);
    gl.FramebufferRenderbuffer(FramebufferTarget, DepthAttachment, RenderbufferTarget, depth);
    auto status = gl.CheckFramebufferStatus(FramebufferTarget);

    gl.BindFramebuffer(DrawFramebuffer, GLuint(draw));
    gl.BindFramebuffer(ReadFramebuffer, GLuint(read));
    glBindTexture(TextureCubeMap, GLuint(boundCube));
    gl.BindRenderbuffer(RenderbufferTarget, GLuint(boundRb));
    if (status != FramebufferComplete) {
        if (framebuffer)
            gl.DeleteFramebuffers(1, &framebuffer);
        if (depth)
            gl.DeleteRenderbuffers(1, &depth);
        if (cubemap)
            glDeleteTextures(1, &cubemap);
        framebuffer = depth = cubemap = 0;
        throw std::runtime_error("Environment cubemap framebuffer incomplete");
    }
}
SkyProbe::~SkyProbe() {
    if (framebuffer)
        gl.DeleteFramebuffers(1, &framebuffer);
    if (depth)
        gl.DeleteRenderbuffers(1, &depth);
    if (cubemap)
        glDeleteTextures(1, &cubemap);
}
void SkyProbe::updateSky(ShaderProgram &skyShader, const GpuMesh &skyTriangle, Vec3 sunDirection,
                         Vec3 sunlight, Vec3 horizonColor, Vec3 zenithColor, float timeSec,
                         float cloudCoverage, float cloudSpeed, bool nightStars,
                         Vec3 heightFogColor, float heightFogDensity) {
    if (valid && approx(sunDirection, lastSun) && approx(sunlight, lastSunlight) &&
        approx(horizonColor, lastHorizon) && approx(zenithColor, lastZenith) &&
        approx(heightFogColor, lastFogCol) && std::abs(cloudCoverage - lastCloud) < 1e-4f &&
        std::abs(heightFogDensity - lastFogDens) < 1e-4f && nightStars == lastStars)
        return;
    GLint prevDraw = 0;
    GLint prevViewport[4] = {0, 0, 0, 0};
    glGetIntegerv(DrawFramebufferBinding, &prevDraw);
    glGetIntegerv(GL_VIEWPORT, prevViewport);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    skyShader.use();
    skyShader.uniform("aspect", 1.f);
    skyShader.uniform("focal", 1.f); // 90 deg FOV for exact cubemap faces
    skyShader.uniform("sunDirection", sunDirection);
    skyShader.uniform("sunlight", sunlight);
    skyShader.uniform("horizonColor", horizonColor);
    skyShader.uniform("zenithColor", zenithColor);
    skyShader.uniform("heightFogColor", heightFogColor);
    skyShader.uniform("timeSec", timeSec);
    skyShader.uniform("cloudCoverage", cloudCoverage);
    skyShader.uniform("cloudSpeed", cloudSpeed);
    skyShader.uniform("heightFogDensity", heightFogDensity);
    skyShader.integer("nightStars", nightStars ? 1 : 0);
    skyShader.integer("linearOutput", 1);

    for (int f = 0; f < 6; ++f) {
        Vec3 fwd, rgt;
        beginFace(f, fwd, rgt);
        skyShader.uniform("forward", fwd);
        skyShader.uniform("right", rgt);
        skyTriangle.draw();
    }
    finishMipmaps();
    gl.BindFramebuffer(DrawFramebuffer, GLuint(prevDraw));
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    glEnable(GL_DEPTH_TEST);

    lastSun = sunDirection;
    lastSunlight = sunlight;
    lastHorizon = horizonColor;
    lastZenith = zenithColor;
    lastFogCol = heightFogColor;
    lastCloud = cloudCoverage;
    lastFogDens = heightFogDensity;
    lastStars = nightStars;
    valid = true;
}
void SkyProbe::beginFace(int face, Vec3 &outForward, Vec3 &outRight) const {
    int f = face < 0 ? 0 : (face > 5 ? 5 : face);
    outForward = faceBases[f].forward;
    outRight = faceBases[f].right;
    gl.BindFramebuffer(DrawFramebuffer, framebuffer);
    gl.FramebufferTexture2D(FramebufferTarget, ColorAttachment0,
                            TextureCubeMapPositiveX + GLenum(f), cubemap, 0);
    glViewport(0, 0, size, size);
    glClear(GL_DEPTH_BUFFER_BIT);
}
void SkyProbe::finishMipmaps() {
    glBindTexture(TextureCubeMap, cubemap);
    gl.GenerateMipmap(TextureCubeMap);
    glBindTexture(TextureCubeMap, 0);
}
void SkyProbe::bind(GLenum textureUnit) const {
    gl.ActiveTexture(textureUnit);
    glBindTexture(TextureCubeMap, cubemap);
}
} // namespace sos
