#pragma once
#include "render/GlFunctions.hpp"
#include <array>
#include <cstddef>
namespace sos {
/// Depth-only sun shadow target supporting configurable resolution and 1 or 2 stabilized cascades.
class ShadowMap {
    GlFunctions &gl;
    std::array<GLuint, 2> framebuffers{}, textures{};
    GLsizei res = 0;
    int cascades = 0;
    void release();

  public:
    static constexpr GLsizei defaultResolution = 1024;
    static constexpr int maxCascades = 2;
    explicit ShadowMap(GlFunctions &, GLsizei resolution = defaultResolution, int cascadeCount = 1);
    ~ShadowMap();
    ShadowMap(const ShadowMap &) = delete;
    ShadowMap &operator=(const ShadowMap &) = delete;
    /// Reallocates only when resolution or cascade count changes.
    bool resize(GLsizei resolution, int cascadeCount = 1);
    void begin(int cascade = 0) const;
    void sample(int cascade = 0, GLenum textureUnit = Texture0) const;
    GLsizei resolution() const { return res; }
    int cascadeCount() const { return cascades; }
    std::size_t bytes() const { return std::size_t(res) * res * 4 * std::size_t(cascades); }
};
} // namespace sos
