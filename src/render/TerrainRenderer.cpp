#include "render/TerrainRenderer.hpp"
#include "core/Profile.hpp"
#include "render/FilamentMath.hpp"
#include "scene/TerrainAsset.hpp"
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <geometry/SurfaceOrientation.h>
#include <math/quat.h>
#include <math/vec2.h>
#include <math/vec3.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace sos {
namespace {
struct TerrainVertex {
    float px, py, pz;
    float u, v;
    filament::math::quatf tangent;
};

Vec3 computeSmoothNormal(const TerrainAsset &ta, int vx, int vz) {
    float hL = ta.heightAt(vx - 1, vz);
    float hR = ta.heightAt(vx + 1, vz);
    float hD = ta.heightAt(vx, vz - 1);
    float hU = ta.heightAt(vx, vz + 1);
    float step = ta.cellSize * 2.0f;
    return unit(Vec3{hL - hR, step, hD - hU}, {0, 1, 0});
}
} // namespace

void TerrainRenderer::init(filament::Engine *engine, filament::Scene *scene,
                           const filament::Material *terrainMat,
                           const filament::Material *wireMat) {
    engine_ = engine;
    scene_ = scene;
    mat_ = terrainMat;
    wireMat_ = wireMat;
}

void TerrainRenderer::destroyTerrain(GpuTerrain &gt) {
    if (!engine_)
        return;
    for (auto &p : gt.patches) {
        if (p.inScene && scene_ && !p.entity.isNull()) {
            scene_->remove(p.entity);
            p.inScene = false;
        }
        if (!p.entity.isNull()) {
            engine_->destroy(p.entity);
            utils::EntityManager::get().destroy(p.entity);
            p.entity = {};
        }
        if (p.vb) {
            engine_->destroy(p.vb);
            p.vb = nullptr;
        }
        if (p.ib) {
            engine_->destroy(p.ib);
            p.ib = nullptr;
        }
        if (p.wireIb) {
            engine_->destroy(p.wireIb);
            p.wireIb = nullptr;
        }
    }
    gt.patches.clear();
    if (gt.splatTex) {
        engine_->destroy(gt.splatTex);
        gt.splatTex = nullptr;
    }
    if (gt.matInst) {
        engine_->destroy(gt.matInst);
        gt.matInst = nullptr;
    }
    if (gt.wireMatInst) {
        engine_->destroy(gt.wireMatInst);
        gt.wireMatInst = nullptr;
    }
}

void TerrainRenderer::clear() {
    for (auto &[id, gt] : terrains_)
        destroyTerrain(gt);
    terrains_.clear();
    mat_ = nullptr;
    wireMat_ = nullptr;
    scene_ = nullptr;
    engine_ = nullptr;
}

void TerrainRenderer::sync(const Scene &scene, const LayerTextureFn &resolveLayerTex,
                           bool wireframe) {
    SOS_PROFILE_SCOPE_N("TerrainRenderer::sync");
    if (!engine_ || !scene_ || !mat_)
        return;

    std::unordered_set<std::uint64_t> seen;
    auto &tm = engine_->getTransformManager();

    for (const auto &ep : scene.entities()) {
        const auto *tc = ep.tryGet<TerrainComponent>();
        if (!ep.active() || !tc || !tc->visible || !tc->asset || !tc->asset->valid())
            continue;

        const auto &ta = *tc->asset;
        seen.insert(ep.id());
        auto &gt = terrains_[ep.id()];

        if (gt.layoutVersion != ta.layoutVersion || gt.patches.size() != ta.patches.size()) {
            destroyTerrain(gt);
            gt.patches.resize(ta.patches.size());
            gt.layoutVersion = ta.layoutVersion;
            gt.splatVersion = 0;
        }

        if (!gt.matInst)
            gt.matInst = mat_->createInstance();
        if (wireframe && wireMat_ && !gt.wireMatInst) {
            gt.wireMatInst = wireMat_->createInstance();
            gt.wireMatInst->setParameter("baseColor", filament::math::float4{0.68f, 0.78f, 0.88f, 1.0f});
        }

        // Update RGBA8 splatmap texture if dirty
        if (!gt.splatTex || gt.splatW != ta.width || gt.splatH != ta.height) {
            if (gt.splatTex)
                engine_->destroy(gt.splatTex);
            gt.splatTex = filament::Texture::Builder()
                              .width(std::uint32_t(ta.width))
                              .height(std::uint32_t(ta.height))
                              .levels(1)
                              .format(filament::Texture::InternalFormat::RGBA8)
                              .sampler(filament::Texture::Sampler::SAMPLER_2D)
                              .build(*engine_);
            gt.splatW = ta.width;
            gt.splatH = ta.height;
            gt.splatVersion = 0;
        }

        if (gt.splatVersion != ta.splatVersion && !ta.splats.empty()) {
            const std::size_t bytes = std::size_t(ta.width) * std::size_t(ta.height) * 4;
            auto *copy = new std::uint8_t[bytes];
            std::memcpy(copy, ta.splats.data(), bytes);
            filament::Texture::PixelBufferDescriptor pbd(
                copy, bytes, filament::Texture::Format::RGBA, filament::Texture::Type::UBYTE,
                [](void *p, std::size_t, void *) { delete[] static_cast<std::uint8_t *>(p); });
            gt.splatTex->setImage(*engine_, 0, std::move(pbd));
            gt.splatVersion = ta.splatVersion;
        }

        // Bind splatmap + 4 layer textures & parameters only when changed
        filament::Texture *layerTex[4] = {
            resolveLayerTex(ta.layers[0]), resolveLayerTex(ta.layers[1]),
            resolveLayerTex(ta.layers[2]), resolveLayerTex(ta.layers[3]),
        };
        bool paramsDirty = !gt.hasBoundMatParams || gt.boundSplatTex != gt.splatTex;
        if (!paramsDirty) {
            for (int li = 0; li < 4; ++li) {
                if (gt.boundLayers[li] != layerTex[li] ||
                    gt.boundScales[li] != ta.layers[li].uvScale ||
                    gt.boundRoughness[li] != ta.layers[li].roughness ||
                    gt.boundTints[li] != ta.layers[li].tint) {
                    paramsDirty = true;
                    break;
                }
            }
        }
        if (paramsDirty) {
            filament::TextureSampler linearClamp(filament::TextureSampler::MinFilter::LINEAR,
                                                 filament::TextureSampler::MagFilter::LINEAR,
                                                 filament::TextureSampler::WrapMode::CLAMP_TO_EDGE);
            filament::TextureSampler linearRepeat(
                filament::TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR,
                filament::TextureSampler::MagFilter::LINEAR,
                filament::TextureSampler::WrapMode::REPEAT);
            gt.matInst->setParameter("splatMap", gt.splatTex, linearClamp);
            gt.matInst->setParameter("layer0", layerTex[0], linearRepeat);
            gt.matInst->setParameter("layer1", layerTex[1], linearRepeat);
            gt.matInst->setParameter("layer2", layerTex[2], linearRepeat);
            gt.matInst->setParameter("layer3", layerTex[3], linearRepeat);
            gt.matInst->setParameter("layerScales",
                                     filament::math::float4{ta.layers[0].uvScale, ta.layers[1].uvScale,
                                                            ta.layers[2].uvScale, ta.layers[3].uvScale});
            gt.matInst->setParameter(
                "layerRoughness",
                filament::math::float4{ta.layers[0].roughness, ta.layers[1].roughness,
                                       ta.layers[2].roughness, ta.layers[3].roughness});
            gt.matInst->setParameter("layerTint0",
                                     filament::math::float4{ta.layers[0].tint.x, ta.layers[0].tint.y,
                                                            ta.layers[0].tint.z, 1.0f});
            gt.matInst->setParameter("layerTint1",
                                     filament::math::float4{ta.layers[1].tint.x, ta.layers[1].tint.y,
                                                            ta.layers[1].tint.z, 1.0f});
            gt.matInst->setParameter("layerTint2",
                                     filament::math::float4{ta.layers[2].tint.x, ta.layers[2].tint.y,
                                                            ta.layers[2].tint.z, 1.0f});
            gt.matInst->setParameter("layerTint3",
                                     filament::math::float4{ta.layers[3].tint.x, ta.layers[3].tint.y,
                                                            ta.layers[3].tint.z, 1.0f});
            gt.boundSplatTex = gt.splatTex;
            for (int li = 0; li < 4; ++li) {
                gt.boundLayers[li] = layerTex[li];
                gt.boundScales[li] = ta.layers[li].uvScale;
                gt.boundRoughness[li] = ta.layers[li].roughness;
                gt.boundTints[li] = ta.layers[li].tint;
            }
            gt.hasBoundMatParams = true;
        }

        WorldTransform wt = scene.worldTransform(ep, scene.interpolateTransforms);
        filament::math::mat4f modelMat = toFilMat4(wt);

        const float hw = ta.halfWidth();
        const float hd = ta.halfDepth();
        const float invW = 1.0f / float(std::max(1, ta.width - 1));
        const float invH = 1.0f / float(std::max(1, ta.height - 1));

        for (std::size_t pi = 0; pi < ta.patches.size(); ++pi) {
            const auto &p = ta.patches[pi];
            auto &gp = gt.patches[pi];

            if (gp.version != p.version || !gp.vb) {
                const int cols = p.x1 - p.x0 + 1;
                const int rows = p.z1 - p.z0 + 1;
                const std::size_t vCount = std::size_t(cols) * std::size_t(rows);

                std::vector<filament::math::float3> positions(vCount);
                std::vector<filament::math::float3> normals(vCount);
                std::vector<filament::math::float2> uvs(vCount);
                std::vector<filament::math::quatf> quats(vCount);
                std::vector<TerrainVertex> verts(vCount);

                for (int rz = 0; rz < rows; ++rz) {
                    int vz = p.z0 + rz;
                    for (int rx = 0; rx < cols; ++rx) {
                        int vx = p.x0 + rx;
                        std::size_t vi = std::size_t(rz) * std::size_t(cols) + std::size_t(rx);
                        Vec3 n = computeSmoothNormal(ta, vx, vz);
                        const float px = float(vx) * ta.cellSize - hw;
                        const float py = ta.heightAt(vx, vz);
                        const float pz = float(vz) * ta.cellSize - hd;
                        const float uu = float(vx) * invW;
                        const float vv = float(vz) * invH;
                        positions[vi] = {px, py, pz};
                        normals[vi] = {n.x, n.y, n.z};
                        uvs[vi] = {uu, vv};
                        verts[vi].px = px;
                        verts[vi].py = py;
                        verts[vi].pz = pz;
                        verts[vi].u = uu;
                        verts[vi].v = vv;
                    }
                }

                std::vector<std::uint32_t> indices;
                std::vector<filament::math::uint3> tris;
                indices.reserve(std::size_t(std::max(0, cols - 1)) *
                                std::size_t(std::max(0, rows - 1)) * 6);
                tris.reserve(std::size_t(std::max(0, cols - 1)) *
                             std::size_t(std::max(0, rows - 1)) * 2);
                for (int rz = 0; rz < rows - 1; ++rz) {
                    int cz = p.z0 + rz;
                    for (int rx = 0; rx < cols - 1; ++rx) {
                        int cx = p.x0 + rx;
                        if (ta.isCellHole(cx, cz))
                            continue;
                        std::uint32_t i00 = std::uint32_t(rz * cols + rx);
                        std::uint32_t i10 = i00 + 1;
                        std::uint32_t i01 = i00 + std::uint32_t(cols);
                        std::uint32_t i11 = i01 + 1;
                        // Matches TerrainAsset & NavMesh diagonal split: (i00, i01, i11) & (i00, i11, i10)
                        indices.push_back(i00);
                        indices.push_back(i01);
                        indices.push_back(i11);
                        indices.push_back(i00);
                        indices.push_back(i11);
                        indices.push_back(i10);
                        tris.push_back({i00, i01, i11});
                        tris.push_back({i00, i11, i10});
                    }
                }

                filament::geometry::SurfaceOrientation *so = nullptr;
                if (!tris.empty()) {
                    so = filament::geometry::SurfaceOrientation::Builder()
                             .vertexCount(vCount)
                             .normals(normals.data())
                             .uvs(uvs.data())
                             .positions(positions.data())
                             .triangleCount(tris.size())
                             .triangles(tris.data())
                             .build();
                }
                if (!so) {
                    so = filament::geometry::SurfaceOrientation::Builder()
                             .vertexCount(vCount)
                             .normals(normals.data())
                             .build();
                }
                if (so) {
                    so->getQuats(quats.data(), vCount);
                    delete so;
                }
                for (std::size_t vi = 0; vi < vCount; ++vi)
                    verts[vi].tangent = quats[vi];

                if (gp.inScene && !gp.entity.isNull()) {
                    scene_->remove(gp.entity);
                    gp.inScene = false;
                }
                if (gp.vb) {
                    engine_->destroy(gp.vb);
                    gp.vb = nullptr;
                }
                if (gp.ib) {
                    engine_->destroy(gp.ib);
                    gp.ib = nullptr;
                }
                if (gp.wireIb) {
                    engine_->destroy(gp.wireIb);
                    gp.wireIb = nullptr;
                }
                gp.indexCount = std::uint32_t(indices.size());
                gp.wireIndexCount = 0;
                gp.version = p.version;

                if (!indices.empty()) {
                    gp.vb = filament::VertexBuffer::Builder()
                                .vertexCount(std::uint32_t(vCount))
                                .bufferCount(1)
                                .attribute(filament::VertexAttribute::POSITION, 0,
                                           filament::VertexBuffer::AttributeType::FLOAT3, 0,
                                           sizeof(TerrainVertex))
                                .attribute(filament::VertexAttribute::UV0, 0,
                                           filament::VertexBuffer::AttributeType::FLOAT2, 12,
                                           sizeof(TerrainVertex))
                                .attribute(filament::VertexAttribute::TANGENTS, 0,
                                           filament::VertexBuffer::AttributeType::FLOAT4, 20,
                                           sizeof(TerrainVertex))
                                .build(*engine_);
                    const std::size_t vbBytes = vCount * sizeof(TerrainVertex);
                    auto *vCopy = new TerrainVertex[vCount];
                    std::memcpy(vCopy, verts.data(), vbBytes);
                    gp.vb->setBufferAt(
                        *engine_, 0,
                        filament::VertexBuffer::BufferDescriptor(
                            vCopy, vbBytes, [](void *ptr, std::size_t, void *) {
                                delete[] static_cast<TerrainVertex *>(ptr);
                            }));

                    gp.ib = filament::IndexBuffer::Builder()
                                .indexCount(gp.indexCount)
                                .bufferType(filament::IndexBuffer::IndexType::UINT)
                                .build(*engine_);
                    const std::size_t ibBytes = indices.size() * sizeof(std::uint32_t);
                    auto *iCopy = new std::uint32_t[indices.size()];
                    std::memcpy(iCopy, indices.data(), ibBytes);
                    gp.ib->setBuffer(
                        *engine_,
                        filament::IndexBuffer::BufferDescriptor(
                            iCopy, ibBytes, [](void *ptr, std::size_t, void *) {
                                delete[] static_cast<std::uint32_t *>(ptr);
                            }));

                    std::vector<std::uint32_t> wireIdx;
                    wireIdx.reserve(indices.size() * 2);
                    for (std::size_t k = 0; k + 2 < indices.size(); k += 3) {
                        std::uint32_t a = indices[k], b = indices[k + 1], c = indices[k + 2];
                        wireIdx.push_back(a); wireIdx.push_back(b);
                        wireIdx.push_back(b); wireIdx.push_back(c);
                        wireIdx.push_back(c); wireIdx.push_back(a);
                    }
                    gp.wireIndexCount = std::uint32_t(wireIdx.size());
                    gp.wireIb = filament::IndexBuffer::Builder()
                                    .indexCount(gp.wireIndexCount)
                                    .bufferType(filament::IndexBuffer::IndexType::UINT)
                                    .build(*engine_);
                    const std::size_t wBytes = wireIdx.size() * sizeof(std::uint32_t);
                    auto *wCopy = new std::uint32_t[wireIdx.size()];
                    std::memcpy(wCopy, wireIdx.data(), wBytes);
                    gp.wireIb->setBuffer(
                        *engine_,
                        filament::IndexBuffer::BufferDescriptor(
                            wCopy, wBytes, [](void *ptr, std::size_t, void *) {
                                delete[] static_cast<std::uint32_t *>(ptr);
                            }));

                    if (gp.entity.isNull())
                        gp.entity = utils::EntityManager::get().create();

                    filament::Box aabb{
                        {float(p.x0) * ta.cellSize - hw, p.minY - 0.1f,
                         float(p.z0) * ta.cellSize - hd},
                        {float(p.x1) * ta.cellSize - hw, p.maxY + 0.1f,
                         float(p.z1) * ta.cellSize - hd}};

                    const bool useWire = wireframe && gt.wireMatInst && gp.wireIb;
                    gp.boundWireframe = useWire;
                    filament::RenderableManager::Builder(1)
                        .boundingBox(aabb)
                        .material(0, useWire ? gt.wireMatInst : gt.matInst)
                        .geometry(0,
                                  useWire ? filament::RenderableManager::PrimitiveType::LINES
                                          : filament::RenderableManager::PrimitiveType::TRIANGLES,
                                  gp.vb, useWire ? gp.wireIb : gp.ib, 0,
                                  useWire ? gp.wireIndexCount : gp.indexCount)
                        .castShadows(!useWire && tc->castsShadow)
                        .receiveShadows(!useWire)
                        .build(*engine_, gp.entity);
                }
            }

            if (!gp.entity.isNull() && gp.indexCount > 0) {
                const bool useWire = wireframe && gt.wireMatInst && gp.wireIb;
                if (gp.boundWireframe != useWire) {
                    auto &rm = engine_->getRenderableManager();
                    if (auto ri = rm.getInstance(gp.entity); ri.isValid()) {
                        rm.setMaterialInstanceAt(ri, 0, useWire ? gt.wireMatInst : gt.matInst);
                        rm.setGeometryAt(
                            ri, 0,
                            useWire ? filament::RenderableManager::PrimitiveType::LINES
                                    : filament::RenderableManager::PrimitiveType::TRIANGLES,
                            gp.vb, useWire ? gp.wireIb : gp.ib, 0,
                            useWire ? gp.wireIndexCount : gp.indexCount);
                        rm.setCastShadows(ri, !useWire && tc->castsShadow);
                        rm.setReceiveShadows(ri, !useWire);
                    }
                    gp.boundWireframe = useWire;
                }
                auto ti = tm.getInstance(gp.entity);
                if (!ti)
                    tm.create(gp.entity, {}, modelMat);
                else
                    tm.setTransform(ti, modelMat);
                if (!gp.inScene) {
                    scene_->addEntity(gp.entity);
                    gp.inScene = true;
                }
            }
        }
    }

    for (auto it = terrains_.begin(); it != terrains_.end();) {
        if (!seen.count(it->first)) {
            destroyTerrain(it->second);
            it = terrains_.erase(it);
        } else {
            ++it;
        }
    }
}

void TerrainRenderer::accumulateStats(std::uint32_t &drawCalls,
                                      std::uint32_t &triangles) const {
    for (const auto &[id, gt] : terrains_) {
        for (const auto &gp : gt.patches) {
            if (gp.inScene && gp.indexCount > 0) {
                ++drawCalls;
                triangles += gp.indexCount / 3u;
            }
        }
    }
}

} // namespace sos
