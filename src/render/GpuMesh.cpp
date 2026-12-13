#include "render/GpuMesh.hpp"
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>
namespace sos {
namespace {
struct FullVertexKey {
    Vertex v;
    float u = 0.f, t = 0.f;
    std::uint8_t j[4]{0, 0, 0, 0};
    float w[4]{0, 0, 0, 0};
    bool operator==(const FullVertexKey &o) const {
        return std::memcmp(this, &o, sizeof(FullVertexKey)) == 0;
    }
};
struct FullVertexKeyHash {
    std::size_t operator()(const FullVertexKey &k) const noexcept {
        constexpr std::size_t nWords = sizeof(FullVertexKey) / sizeof(std::uint32_t);
        std::uint32_t words[nWords];
        std::memcpy(words, &k, sizeof(words));
        std::size_t h = 0x9e3779b97f4a7c15ull;
        for (auto w : words)
            h ^= std::size_t(w) + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h;
    }
};
} // namespace

GpuMesh::GpuMesh(GlFunctions &api) : gl(api) {
    gl.GenVertexArrays(1, &vao);
    gl.GenBuffers(1, &buffer);
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, buffer);
    for (unsigned i = 0; i < 3; ++i) {
        gl.EnableVertexAttribArray(i);
        gl.VertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                               reinterpret_cast<const void *>(i * 3 * sizeof(float)));
    }
    gl.DisableVertexAttribArray(3);
    gl.VertexAttrib2f(3, 0.f, 0.f);
    gl.DisableVertexAttribArray(9);
    gl.DisableVertexAttribArray(10);
}
GpuMesh::~GpuMesh() {
    if (skinWeightsBuffer)
        gl.DeleteBuffers(1, &skinWeightsBuffer);
    if (skinJointsBuffer)
        gl.DeleteBuffers(1, &skinJointsBuffer);
    if (indexBuffer)
        gl.DeleteBuffers(1, &indexBuffer);
    if (uvBuffer)
        gl.DeleteBuffers(1, &uvBuffer);
    gl.DeleteBuffers(1, &buffer);
    gl.DeleteVertexArrays(1, &vao);
}
void GpuMesh::disableSkinAttribs() {
    if (skinEnabled) {
        gl.DisableVertexAttribArray(9);
        gl.DisableVertexAttribArray(10);
        skinEnabled = false;
    }
}
void GpuMesh::computeBounds(const Mesh &m) {
    float maxSq = 0.f;
    for (const auto &v : m) {
        float d2 = v.x * v.x + v.y * v.y + v.z * v.z;
        if (d2 > maxSq)
            maxSq = d2;
    }
    localRadius = maxSq > 0.f ? std::sqrt(maxSq) : 1.f;
}
void GpuMesh::upload(const Mesh &m, GLenum usage) {
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, buffer);
    gl.BufferData(ArrayBuffer, m.size() * sizeof(Vertex), m.data(), usage);
    if (uvEnabled) {
        gl.DisableVertexAttribArray(3);
        gl.VertexAttrib2f(3, 0.f, 0.f);
        uvEnabled = false;
    }
    disableSkinAttribs();
    indexCount = 0;
    count = GLsizei(m.size());
    computeBounds(m);
}
void GpuMesh::uploadWelded(const Mesh &m, GLenum usage) { uploadWelded(m, {}, nullptr, usage); }
void GpuMesh::uploadWelded(const Mesh &m, std::span<const float> uvs, const SkinData *skin,
                           GLenum usage) {
    if (m.empty()) {
        upload(m, usage);
        return;
    }
    const bool hasUv = uvs.size() == m.size() * 2;
    const bool hasSk = skin && skin->validFor(m.size());

    std::vector<Vertex> unique;
    std::vector<float> uniqueUvs;
    std::vector<std::uint8_t> uniqueJoints;
    std::vector<float> uniqueWeights;
    unique.reserve(m.size() / 2 + 16);
    if (hasUv)
        uniqueUvs.reserve(m.size() + 32);
    if (hasSk) {
        uniqueJoints.reserve(m.size() * 2 + 64);
        uniqueWeights.reserve(m.size() * 2 + 64);
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(m.size());
    std::unordered_map<FullVertexKey, std::uint32_t, FullVertexKeyHash> table;
    table.reserve(m.size());

    for (std::size_t i = 0; i < m.size(); ++i) {
        FullVertexKey k{};
        k.v = m[i];
        if (hasUv) {
            k.u = uvs[i * 2];
            k.t = uvs[i * 2 + 1];
        }
        if (hasSk) {
            for (int b = 0; b < 4; ++b) {
                k.j[b] = skin->joints[i * 4 + b];
                k.w[b] = skin->weights[i * 4 + b];
            }
        }
        auto [it, inserted] = table.emplace(k, std::uint32_t(unique.size()));
        if (inserted) {
            unique.push_back(k.v);
            if (hasUv) {
                uniqueUvs.push_back(k.u);
                uniqueUvs.push_back(k.t);
            }
            if (hasSk) {
                for (int b = 0; b < 4; ++b) {
                    uniqueJoints.push_back(k.j[b]);
                    uniqueWeights.push_back(k.w[b]);
                }
            }
        }
        indices.push_back(it->second);
    }

    const bool useIndexed = unique.size() * 10 < m.size() * 9;
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, buffer);
    if (useIndexed) {
        gl.BufferData(ArrayBuffer, unique.size() * sizeof(Vertex), unique.data(), usage);
        if (!indexBuffer)
            gl.GenBuffers(1, &indexBuffer);
        gl.BindBuffer(ElementArrayBuffer, indexBuffer);
        gl.BufferData(ElementArrayBuffer, indices.size() * sizeof(std::uint32_t), indices.data(),
                      usage);
        count = GLsizei(unique.size());
        indexCount = GLsizei(indices.size());
        computeBounds(unique);
    } else {
        gl.BufferData(ArrayBuffer, m.size() * sizeof(Vertex), m.data(), usage);
        indexCount = 0;
        count = GLsizei(m.size());
        computeBounds(m);
    }

    if (hasUv) {
        if (!uvBuffer)
            gl.GenBuffers(1, &uvBuffer);
        gl.BindBuffer(ArrayBuffer, uvBuffer);
        const float *uvPtr = useIndexed ? uniqueUvs.data() : uvs.data();
        const std::size_t uvFloats = useIndexed ? uniqueUvs.size() : uvs.size();
        gl.BufferData(ArrayBuffer, uvFloats * sizeof(float), uvPtr, usage);
        gl.EnableVertexAttribArray(3);
        gl.VertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        uvEnabled = true;
    } else if (uvEnabled) {
        gl.DisableVertexAttribArray(3);
        gl.VertexAttrib2f(3, 0.f, 0.f);
        uvEnabled = false;
    }

    if (hasSk) {
        if (!skinJointsBuffer)
            gl.GenBuffers(1, &skinJointsBuffer);
        if (!skinWeightsBuffer)
            gl.GenBuffers(1, &skinWeightsBuffer);
        const std::uint8_t *jPtr = useIndexed ? uniqueJoints.data() : skin->joints.data();
        const std::size_t jCount = useIndexed ? uniqueJoints.size() : skin->joints.size();
        const float *wPtr = useIndexed ? uniqueWeights.data() : skin->weights.data();
        const std::size_t wCount = useIndexed ? uniqueWeights.size() : skin->weights.size();

        gl.BindBuffer(ArrayBuffer, skinJointsBuffer);
        gl.BufferData(ArrayBuffer, jCount * sizeof(std::uint8_t), jPtr, usage);
        gl.EnableVertexAttribArray(9);
        gl.VertexAttribPointer(9, 4, GL_UNSIGNED_BYTE, GL_FALSE, 4 * sizeof(std::uint8_t), nullptr);

        gl.BindBuffer(ArrayBuffer, skinWeightsBuffer);
        gl.BufferData(ArrayBuffer, wCount * sizeof(float), wPtr, usage);
        gl.EnableVertexAttribArray(10);
        gl.VertexAttribPointer(10, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
        skinEnabled = true;
    } else {
        disableSkinAttribs();
    }
}
void GpuMesh::upload(const Mesh &m, std::span<const float> uvs, GLenum usage) {
    upload(m, usage);
    if (uvs.size() != m.size() * 2)
        return;
    if (!uvBuffer)
        gl.GenBuffers(1, &uvBuffer);
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, uvBuffer);
    gl.BufferData(ArrayBuffer, uvs.size() * sizeof(float), uvs.data(), usage);
    gl.EnableVertexAttribArray(3);
    gl.VertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    uvEnabled = true;
}
void GpuMesh::bindInstanceRange(GLuint instanceVbo, std::size_t byteOffset, GLsizei stride) {
    if (boundInstanceVbo == instanceVbo && boundInstanceOffset == byteOffset && instanceVbo != 0)
        return;
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, instanceVbo);
    const bool firstBind = boundInstanceVbo != instanceVbo;
    for (unsigned i = 0; i < 5; ++i) {
        GLuint loc = 4 + i;
        if (firstBind) {
            gl.EnableVertexAttribArray(loc);
            gl.VertexAttribDivisor(loc, 1);
        }
        gl.VertexAttribPointer(
            loc, 4, GL_FLOAT, GL_FALSE, stride,
            reinterpret_cast<const void *>(byteOffset + std::size_t(i) * 4 * sizeof(float)));
    }
    boundInstanceVbo = instanceVbo;
    boundInstanceOffset = byteOffset;
}
void GpuMesh::draw() const {
    gl.BindVertexArray(vao);
    if (indexCount > 0)
        glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);
    else
        glDrawArrays(GL_TRIANGLES, 0, count);
}
void GpuMesh::drawInstanced(GLsizei instances) const {
    if (instances <= 0)
        return;
    gl.BindVertexArray(vao);
    if (indexCount > 0)
        gl.DrawElementsInstanced(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr, instances);
    else
        gl.DrawArraysInstanced(GL_TRIANGLES, 0, count, instances);
}
} // namespace sos
