#pragma once
#include "mesh/MarchingCubes.hpp"
#include "render/GlFunctions.hpp"
#include "scene/MeshComponent.hpp"
#include <cstdint>
#include <span>
namespace sos {
/// Owns one VAO/VBO pair plus optional UV buffer, skeletal skinning buffers (attributes 9..10),
/// and element index buffer (EBO). Supports indexed drawing, GPU instancing (attributes 4..8),
/// and tight local bounding radius. Vertex layout (9 floats) stays unchanged for determinism.
class GpuMesh {
    GlFunctions &gl;
    GLuint vao{}, buffer{}, uvBuffer{}, indexBuffer{}, skinJointsBuffer{}, skinWeightsBuffer{};
    GLuint boundInstanceVbo{};
    std::size_t boundInstanceOffset = std::size_t(-1);
    GLsizei count{}, indexCount{};
    float localRadius = 1.f;
    bool uvEnabled = false;
    bool skinEnabled = false;
    void computeBounds(const Mesh &);
    void disableSkinAttribs();

  public:
    explicit GpuMesh(GlFunctions &);
    ~GpuMesh();
    GpuMesh(const GpuMesh &) = delete;
    GpuMesh &operator=(const GpuMesh &) = delete;
    /// Non-indexed upload (fastest for dynamic per-frame buffers such as HudOverlay).
    void upload(const Mesh &, GLenum usage = StaticDraw);
    /// Deduplicates shared vertices into an Element Array Buffer (2x-4x fewer vertex shaders).
    void uploadWelded(const Mesh &, GLenum usage = StaticDraw);
    /// UV- and Skin-aware welded upload: preserves UV and bone-weight seams without collapsing.
    void uploadWelded(const Mesh &, std::span<const float> uvs, const SkinData *skin = nullptr,
                      GLenum usage = StaticDraw);
    /// Uploads vertices together with explicit per-vertex (u, v) coordinates (2 floats per vertex).
    void upload(const Mesh &, std::span<const float> uvs, GLenum usage = StaticDraw);
    /// Binds per-instance vec4 attributes (locations 4..8, divisor 1) starting at byteOffset.
    void bindInstanceRange(GLuint instanceVbo, std::size_t byteOffset, GLsizei stride);
    bool hasUvs() const { return uvEnabled; }
    bool hasSkin() const { return skinEnabled; }
    bool isIndexed() const { return indexCount > 0; }
    float boundingRadius() const { return localRadius; }
    std::uint32_t triangleCount() const { return std::uint32_t((indexCount ? indexCount : count) / 3); }
    void draw() const;
    void drawInstanced(GLsizei instances) const;
};
} // namespace sos
