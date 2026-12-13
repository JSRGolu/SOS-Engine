#pragma once
#include "core/Math.hpp"
#include "render/Camera.hpp"
#include "render/GlFunctions.hpp"
#include "render/GpuMesh.hpp"
#include "render/ShaderProgram.hpp"
#include <cstddef>
namespace sos {
/// Owns an HDR mipmapped cubemap (64x64 per face) for procedural sky environment reflections
/// (Milestone D) and opt-in local reflection probes (Milestone E).
class SkyProbe {
    GlFunctions &gl;
    GLuint framebuffer = 0, cubemap = 0, depth = 0;
    GLsizei size = 64;
    // Cached sky signature so the procedural sky cubemap only re-renders when lighting changes.
    bool valid = false;
    Vec3 lastSun{}, lastSunlight{}, lastHorizon{}, lastZenith{}, lastFogCol{};
    float lastCloud = -1.f, lastFogDens = -1.f;
    bool lastStars = false;

  public:
    static constexpr GLsizei resolution = 64;
    static constexpr float maxMipLevel = 6.f; // log2(64)
    explicit SkyProbe(GlFunctions &, GLsizei faceSize = resolution);
    ~SkyProbe();
    SkyProbe(const SkyProbe &) = delete;
    SkyProbe &operator=(const SkyProbe &) = delete;
    /// Renders the procedural sky shader into all six faces if lighting parameters changed.
    void updateSky(ShaderProgram &skyShader, const GpuMesh &skyTriangle, Vec3 sunDirection,
                   Vec3 sunlight, Vec3 horizonColor, Vec3 zenithColor, float timeSec = 0.f,
                   float cloudCoverage = 0.f, float cloudSpeed = 0.f, bool nightStars = false,
                   Vec3 heightFogColor = {}, float heightFogDensity = 0.f);
    /// Begins rendering face [0..5] of a local scene cubemap at `origin`; sets camera basis & 90 deg.
    /// Returns forward and right vectors for that face.
    void beginFace(int face, Vec3 &outForward, Vec3 &outRight) const;
    /// Generates mipmaps across all six cubemap faces for roughness-filtered reflections.
    void finishMipmaps();
    void bind(GLenum textureUnit) const;
    GLuint texture() const { return cubemap; }
    GLsizei faceSize() const { return size; }
    std::size_t bytes() const {
        // 6 faces * RGBA16F (8 bytes) * ~1.33 mip chain + depth renderbuffer.
        return std::size_t(size) * size * 6 * 11 + std::size_t(size) * size * 4;
    }
};
} // namespace sos
