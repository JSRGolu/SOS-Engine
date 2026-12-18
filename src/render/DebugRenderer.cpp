#include "render/DebugRenderer.hpp"
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/VertexBuffer.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sos {
namespace {
struct DebugGpuVertex {
    float x, y, z;
    std::uint32_t rgba;
};

std::uint32_t packColor(const Vec3 &col, float alpha) {
    auto u8 = [](float f) -> std::uint32_t {
        return std::uint32_t(std::clamp(int(f * 255.0f + 0.5f), 0, 255));
    };
    return u8(col.x) | (u8(col.y) << 8) | (u8(col.z) << 16) | (u8(alpha) << 24);
}
} // namespace

void DebugRenderer::init(filament::Engine *engine, filament::Scene *scene,
                         const filament::Material *debugMat) {
    engine_ = engine;
    scene_ = scene;
    mat_ = debugMat;
    if (engine_ && mat_) {
        matInst_ = mat_->createInstance();
    }
}

void DebugRenderer::destroyBatches() {
    if (!engine_)
        return;
    auto destroyBatch = [&](Batch &b) {
        if (b.inScene && scene_ && !b.entity.isNull()) {
            scene_->remove(b.entity);
            b.inScene = false;
        }
        if (!b.entity.isNull()) {
            engine_->destroy(b.entity);
            utils::EntityManager::get().destroy(b.entity);
            b.entity = {};
        }
        if (b.vb) {
            engine_->destroy(b.vb);
            b.vb = nullptr;
        }
        if (b.ib) {
            engine_->destroy(b.ib);
            b.ib = nullptr;
        }
        b.capVerts = 0;
        b.capIndices = 0;
    };
    destroyBatch(lineBatch_);
    destroyBatch(triBatch_);
}

void DebugRenderer::clear() {
    destroyBatches();
    if (engine_ && matInst_) {
        engine_->destroy(matInst_);
        matInst_ = nullptr;
    }
    mat_ = nullptr;
    scene_ = nullptr;
    engine_ = nullptr;
}

void DebugRenderer::uploadAndSync(const DebugDraw &dbg) {
    if (!engine_ || !scene_ || !matInst_)
        return;

    std::vector<DebugGpuVertex> lineVerts;
    lineVerts.reserve(dbg.depthLines.size() + dbg.xrayLines.size());
    for (const auto &v : dbg.depthLines) {
        lineVerts.push_back({v.x, v.y, v.z, packColor({v.r, v.g, v.b}, v.a)});
    }
    for (const auto &v : dbg.xrayLines) {
        lineVerts.push_back({v.x, v.y, v.z, packColor({v.r, v.g, v.b}, v.a)});
    }

    std::vector<DebugGpuVertex> triVerts;
    triVerts.reserve(dbg.xrayTris.size());
    for (const auto &v : dbg.xrayTris) {
        triVerts.push_back({v.x, v.y, v.z, packColor({v.r, v.g, v.b}, v.a)});
    }

    auto syncBatch = [&](Batch &b, const std::vector<DebugGpuVertex> &verts,
                         filament::RenderableManager::PrimitiveType primType, int priority) {
        if (verts.empty()) {
            if (b.inScene && !b.entity.isNull()) {
                scene_->remove(b.entity);
                b.inScene = false;
            }
            return;
        }
        const std::size_t nVerts = verts.size();
        if (nVerts > b.capVerts) {
            if (b.inScene && !b.entity.isNull()) {
                scene_->remove(b.entity);
                b.inScene = false;
            }
            if (b.vb) engine_->destroy(b.vb);
            if (b.ib) engine_->destroy(b.ib);
            b.capVerts = std::max(nVerts, std::size_t(512));
            b.capIndices = b.capVerts;

            b.vb = filament::VertexBuffer::Builder()
                       .vertexCount(std::uint32_t(b.capVerts))
                       .bufferCount(1)
                       .attribute(filament::VertexAttribute::POSITION, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT3, 0,
                                  sizeof(DebugGpuVertex))
                       .attribute(filament::VertexAttribute::COLOR, 0,
                                  filament::VertexBuffer::AttributeType::UBYTE4, 12,
                                  sizeof(DebugGpuVertex))
                       .normalized(filament::VertexAttribute::COLOR)
                       .build(*engine_);

            b.ib = filament::IndexBuffer::Builder()
                       .indexCount(std::uint32_t(b.capIndices))
                       .bufferType(filament::IndexBuffer::IndexType::UINT)
                       .build(*engine_);
            auto *idxBuf = new std::uint32_t[b.capIndices];
            for (std::size_t i = 0; i < b.capIndices; ++i)
                idxBuf[i] = std::uint32_t(i);
            b.ib->setBuffer(
                *engine_,
                filament::IndexBuffer::BufferDescriptor(
                    idxBuf, b.capIndices * sizeof(std::uint32_t),
                    [](void *p, std::size_t, void *) { delete[] static_cast<std::uint32_t *>(p); }));

            if (b.entity.isNull())
                b.entity = utils::EntityManager::get().create();
        }

        const std::size_t byteSize = nVerts * sizeof(DebugGpuVertex);
        auto *vCopy = new DebugGpuVertex[nVerts];
        std::memcpy(vCopy, verts.data(), byteSize);
        b.vb->setBufferAt(
            *engine_, 0,
            filament::VertexBuffer::BufferDescriptor(
                vCopy, byteSize,
                [](void *p, std::size_t, void *) { delete[] static_cast<DebugGpuVertex *>(p); }));

        filament::RenderableManager::Builder(1)
            .boundingBox({{-10000.0f, -10000.0f, -10000.0f}, {10000.0f, 10000.0f, 10000.0f}})
            .material(0, matInst_)
            .geometry(0, primType, b.vb, b.ib, 0, std::uint32_t(nVerts))
            .culling(false)
            .castShadows(false)
            .receiveShadows(false)
            .priority(std::uint8_t(priority))
            .build(*engine_, b.entity);

        if (!b.inScene) {
            scene_->addEntity(b.entity);
            b.inScene = true;
        }
    };

    syncBatch(lineBatch_, lineVerts, filament::RenderableManager::PrimitiveType::LINES, 6);
    syncBatch(triBatch_, triVerts, filament::RenderableManager::PrimitiveType::TRIANGLES, 6);
}

} // namespace sos
