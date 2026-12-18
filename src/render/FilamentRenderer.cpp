#include "render/FilamentRenderer.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "render/DebugRenderer.hpp"
#include "render/FilamentHudRenderer.hpp"
#include "render/FilamentMath.hpp"
#include "render/GltfManager.hpp"
#include "render/IblManager.hpp"
#include "render/TerrainRenderer.hpp"
#include "scene/Components.hpp"
#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderTarget.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/ToneMapper.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <geometry/SurfaceOrientation.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace sos {
namespace {

struct PbrVertex {
    float px, py, pz;
    float u, v;
    filament::math::quatf tangent;
};

std::vector<std::uint8_t> readBinaryFile(const std::filesystem::path &p) {
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    if (!in)
        return {};
    auto sz = in.tellg();
    if (sz <= 0)
        return {};
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(sz));
    if (!in.read(reinterpret_cast<char *>(out.data()), sz))
        return {};
    return out;
}

filament::Material *loadMat(filament::Engine &engine, const std::filesystem::path &dir,
                            const char *name) {
    auto bytes = readBinaryFile(dir / name);
    if (bytes.empty()) {
        Log::warn("FilamentRenderer: missing material '" + (dir / name).string() + "'");
        return nullptr;
    }
    return filament::Material::Builder().package(bytes.data(), bytes.size()).build(engine);
}

struct GpuMeshEntry {
    filament::VertexBuffer *vb = nullptr;
    filament::IndexBuffer *ib = nullptr;
    filament::IndexBuffer *wireIb = nullptr;
    std::uint32_t indexCount = 0;
    std::uint32_t wireIndexCount = 0;
    filament::Box aabb{};
    std::shared_ptr<const Mesh> meshRef;
    UvAsset uvRef;
};

struct SyncedEntity {
    utils::Entity filEntity{};
    bool inScene = false;
    bool isLight = false;
    filament::MaterialInstance *matInst = nullptr;
    const filament::Material *matProto = nullptr;
};

} // namespace

struct FilamentRenderer::Impl {
    filament::Engine *engine = nullptr;
    filament::Renderer *renderer = nullptr;
    filament::SwapChain *swapChain = nullptr;
    filament::Scene *scene = nullptr;
    filament::View *view = nullptr;
    filament::Camera *camera = nullptr;
    utils::Entity cameraEnt{};

    filament::Scene *overlayScene = nullptr;
    filament::View *overlayView = nullptr;
    filament::Camera *overlayCamera = nullptr;
    utils::Entity overlayCameraEnt{};

    filament::ColorGrading *colorGrading = nullptr;
    PostSettings cachedPost{};
    bool hasCachedPost = false;

    // Off-screen render target for docked Studio viewport
    filament::Texture *rtColor = nullptr;
    filament::Texture *rtDepth = nullptr;
    filament::RenderTarget *renderTarget = nullptr;
    std::uint32_t rtW = 0, rtH = 0;

    // Materials
    filament::Material *matPbr = nullptr;
    filament::Material *matPbrMask = nullptr;
    filament::Material *matPbrFade = nullptr;
    filament::Material *matToon = nullptr;
    filament::Material *matSolid = nullptr;
    filament::Material *matWire = nullptr;
    filament::Material *matTerrain = nullptr;
    filament::Material *matDebug = nullptr;
    filament::Material *matDebugXray = nullptr;

    // Sun light
    utils::Entity sunEnt{};
    bool sunInScene = false;

    // Subsystems
    std::unique_ptr<IblManager> ibl;
    std::unique_ptr<GltfManager> gltf;
    std::unique_ptr<TerrainRenderer> terrain;
    std::unique_ptr<DebugRenderer> debug;
    std::unique_ptr<FilamentHudRenderer> hud;

    // Caches
    filament::Texture *whiteTex = nullptr;
    std::unordered_map<const TextureImage *, filament::Texture *> texCache;
    std::unordered_map<std::uint32_t, filament::Texture *> procTexCache;
    std::unordered_map<const Mesh *, GpuMeshEntry> meshCache;
    std::unordered_map<std::uint64_t, SyncedEntity> entities;
    std::unordered_map<std::uint32_t, std::uint64_t> filIdToUuid;

    std::uint64_t lastPickedUuid = 0;
    RenderStats stats{};
    std::uint32_t swapW = 1280;
    std::uint32_t swapH = 720;
    bool headlessOffscreen = false;

    filament::Texture *ensureWhiteTex() {
        if (whiteTex || !engine)
            return whiteTex;
        whiteTex = filament::Texture::Builder()
                       .width(1)
                       .height(1)
                       .levels(1)
                       .format(filament::Texture::InternalFormat::RGBA8)
                       .sampler(filament::Texture::Sampler::SAMPLER_2D)
                       .build(*engine);
        auto *px = new std::uint8_t[4]{255, 255, 255, 255};
        filament::Texture::PixelBufferDescriptor pbd(
            px, 4, filament::Texture::Format::RGBA, filament::Texture::Type::UBYTE,
            [](void *p, std::size_t, void *) { delete[] static_cast<std::uint8_t *>(p); });
        whiteTex->setImage(*engine, 0, std::move(pbd));
        return whiteTex;
    }

    filament::Texture *getTexture(const TextureImagePtr &img) {
        if (!img || !img->valid() || !engine)
            return ensureWhiteTex();
        auto it = texCache.find(img.get());
        if (it != texCache.end())
            return it->second;

        auto fmt = img->srgb ? filament::Texture::InternalFormat::SRGB8_A8
                             : filament::Texture::InternalFormat::RGBA8;
        filament::Texture *tex = filament::Texture::Builder()
                                     .width(img->width)
                                     .height(img->height)
                                     .levels(0xff)
                                     .usage(filament::Texture::Usage::DEFAULT |
                                            filament::Texture::Usage::GEN_MIPMAPPABLE)
                                     .format(fmt)
                                     .sampler(filament::Texture::Sampler::SAMPLER_2D)
                                     .build(*engine);
        const std::size_t bytes = img->pixels.size();
        auto *copy = new std::uint8_t[bytes];
        std::memcpy(copy, img->pixels.data(), bytes);
        filament::Texture::PixelBufferDescriptor pbd(
            copy, bytes, filament::Texture::Format::RGBA, filament::Texture::Type::UBYTE,
            [](void *p, std::size_t, void *) { delete[] static_cast<std::uint8_t *>(p); });
        tex->setImage(*engine, 0, std::move(pbd));
        tex->generateMipmaps(*engine);
        texCache.emplace(img.get(), tex);
        return tex;
    }

    filament::Texture *getProceduralTexture(ProceduralTexture pt) {
        if (pt == ProceduralTexture::None || !engine)
            return ensureWhiteTex();
        const std::uint32_t key = std::uint32_t(pt);
        auto it = procTexCache.find(key);
        if (it != procTexCache.end())
            return it->second;

        // Generate smooth tileable 64x64 procedural RGBA8 texture (bilinear value noise, no harsh static)
        constexpr unsigned kSz = 64;
        auto hash2 = [&](unsigned gx, unsigned gy, unsigned period, std::uint32_t seed) -> float {
            gx %= period;
            gy %= period;
            std::uint32_t h = (gx * 73856093u) ^ (gy * 19349663u) ^ (seed * 83492791u);
            h ^= h >> 13;
            h *= 1274126177u;
            h ^= h >> 15;
            return float(h & 0xFFFFu) / 65535.0f;
        };
        auto tileNoise = [&](unsigned x, unsigned y, unsigned period, std::uint32_t seed) -> float {
            float fx = (float(x) / float(kSz)) * float(period);
            float fy = (float(y) / float(kSz)) * float(period);
            unsigned x0 = unsigned(fx), y0 = unsigned(fy);
            float tx = fx - float(x0), ty = fy - float(y0);
            tx = tx * tx * (3.f - 2.f * tx);
            ty = ty * ty * (3.f - 2.f * ty);
            float a = hash2(x0, y0, period, seed);
            float b = hash2(x0 + 1, y0, period, seed);
            float c = hash2(x0, y0 + 1, period, seed);
            float d = hash2(x0 + 1, y0 + 1, period, seed);
            return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
        };
        std::vector<std::uint8_t> px(kSz * kSz * 4);
        for (unsigned y = 0; y < kSz; ++y) {
            for (unsigned x = 0; x < kSz; ++x) {
                float n = tileNoise(x, y, 8, key) * 0.65f + tileNoise(x, y, 16, key + 17u) * 0.35f;
                float r = 0.8f, g = 0.8f, b = 0.8f;
                switch (pt) {
                case ProceduralTexture::Stone:
                case ProceduralTexture::CliffRock:
                    r = g = b = 0.78f + (n - 0.5f) * 0.16f;
                    break;
                case ProceduralTexture::DirtRoad:
                    r = 0.66f + (n - 0.5f) * 0.14f;
                    g = 0.54f + (n - 0.5f) * 0.12f;
                    b = 0.40f + (n - 0.5f) * 0.10f;
                    break;
                case ProceduralTexture::Grass:
                    r = 0.42f + (n - 0.5f) * 0.12f;
                    g = 0.66f + (n - 0.5f) * 0.16f;
                    b = 0.32f + (n - 0.5f) * 0.08f;
                    break;
                case ProceduralTexture::Brick: {
                    bool mortar = (y % 16 == 0) || (((x + ((y / 16) % 2) * 16) % 32) == 0);
                    r = mortar ? 0.74f : (0.72f + (n - 0.5f) * 0.12f);
                    g = mortar ? 0.72f : (0.38f + (n - 0.5f) * 0.08f);
                    b = mortar ? 0.68f : (0.30f + (n - 0.5f) * 0.06f);
                    break;
                }
                case ProceduralTexture::Metal:
                    r = g = b = 0.88f + (tileNoise(x, y / 4, 8, key + 3u) - 0.5f) * 0.08f;
                    break;
                case ProceduralTexture::Checker: {
                    bool chk = (((x / 8) + (y / 8)) & 1) != 0;
                    r = g = b = chk ? 0.86f : 0.38f;
                    break;
                }
                default: break;
                }
                std::size_t idx = (std::size_t(y) * kSz + x) * 4;
                px[idx + 0] = std::uint8_t(std::clamp(r * 255.f, 0.f, 255.f));
                px[idx + 1] = std::uint8_t(std::clamp(g * 255.f, 0.f, 255.f));
                px[idx + 2] = std::uint8_t(std::clamp(b * 255.f, 0.f, 255.f));
                px[idx + 3] = 255;
            }
        }
        filament::Texture *tex = filament::Texture::Builder()
                                     .width(kSz)
                                     .height(kSz)
                                     .levels(0xff)
                                     .usage(filament::Texture::Usage::DEFAULT |
                                            filament::Texture::Usage::GEN_MIPMAPPABLE)
                                     .format(filament::Texture::InternalFormat::SRGB8_A8)
                                     .sampler(filament::Texture::Sampler::SAMPLER_2D)
                                     .build(*engine);
        auto *copy = new std::uint8_t[px.size()];
        std::memcpy(copy, px.data(), px.size());
        filament::Texture::PixelBufferDescriptor pbd(
            copy, px.size(), filament::Texture::Format::RGBA, filament::Texture::Type::UBYTE,
            [](void *p, std::size_t, void *) { delete[] static_cast<std::uint8_t *>(p); });
        tex->setImage(*engine, 0, std::move(pbd));
        tex->generateMipmaps(*engine);
        procTexCache.emplace(key, tex);
        return tex;
    }

    GpuMeshEntry *getOrBuildMesh(const std::shared_ptr<const Mesh> &meshPtr,
                                 const UvAsset &uvPtr) {
        if (!meshPtr || meshPtr->empty() || !engine)
            return nullptr;
        auto it = meshCache.find(meshPtr.get());
        if (it != meshCache.end())
            return &it->second;

        const auto &src = *meshPtr;
        const std::size_t vCount = src.size();
        std::vector<filament::math::float3> normals(vCount);
        std::vector<filament::math::quatf> quats(vCount);

        Vec3 bMin{1e9f, 1e9f, 1e9f}, bMax{-1e9f, -1e9f, -1e9f};
        for (std::size_t i = 0; i < vCount; ++i) {
            const auto &v = src[i];
            normals[i] = {v.nx, v.ny, v.nz};
            bMin.x = std::min(bMin.x, v.x);
            bMin.y = std::min(bMin.y, v.y);
            bMin.z = std::min(bMin.z, v.z);
            bMax.x = std::max(bMax.x, v.x);
            bMax.y = std::max(bMax.y, v.y);
            bMax.z = std::max(bMax.z, v.z);
        }
        auto *so = filament::geometry::SurfaceOrientation::Builder()
                       .vertexCount(vCount)
                       .normals(normals.data())
                       .build();
        so->getQuats(quats.data(), vCount);
        delete so;

        std::vector<PbrVertex> verts(vCount);
        const bool hasUvs = uvPtr && uvPtr->size() == vCount * 2;
        for (std::size_t i = 0; i < vCount; ++i) {
            verts[i].px = src[i].x;
            verts[i].py = src[i].y;
            verts[i].pz = src[i].z;
            if (hasUvs) {
                verts[i].u = (*uvPtr)[i * 2 + 0];
                verts[i].v = (*uvPtr)[i * 2 + 1];
            } else {
                // Box-projection fallback UVs from dominant normal axis (avoids diagonal streaks).
                float ax = std::abs(src[i].nx), ay = std::abs(src[i].ny), az = std::abs(src[i].nz);
                if (ay >= ax && ay >= az) {
                    verts[i].u = src[i].x + 0.5f;
                    verts[i].v = src[i].z + 0.5f;
                } else if (ax >= ay && ax >= az) {
                    verts[i].u = src[i].z + 0.5f;
                    verts[i].v = src[i].y + 0.5f;
                } else {
                    verts[i].u = src[i].x + 0.5f;
                    verts[i].v = src[i].y + 0.5f;
                }
            }
            verts[i].tangent = quats[i];
        }

        GpuMeshEntry entry;
        entry.meshRef = meshPtr;
        entry.uvRef = uvPtr;
        entry.indexCount = std::uint32_t(vCount);
        entry.aabb = {{bMin.x, bMin.y, bMin.z}, {bMax.x, bMax.y, bMax.z}};

        entry.vb = filament::VertexBuffer::Builder()
                       .vertexCount(std::uint32_t(vCount))
                       .bufferCount(1)
                       .attribute(filament::VertexAttribute::POSITION, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT3, 0,
                                  sizeof(PbrVertex))
                       .attribute(filament::VertexAttribute::UV0, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT2, 12,
                                  sizeof(PbrVertex))
                       .attribute(filament::VertexAttribute::TANGENTS, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT4, 20,
                                  sizeof(PbrVertex))
                       .build(*engine);
        const std::size_t vbBytes = vCount * sizeof(PbrVertex);
        auto *vCopy = new PbrVertex[vCount];
        std::memcpy(vCopy, verts.data(), vbBytes);
        entry.vb->setBufferAt(
            *engine, 0,
            filament::VertexBuffer::BufferDescriptor(
                vCopy, vbBytes,
                [](void *p, std::size_t, void *) { delete[] static_cast<PbrVertex *>(p); }));

        entry.ib = filament::IndexBuffer::Builder()
                       .indexCount(entry.indexCount)
                       .bufferType(filament::IndexBuffer::IndexType::UINT)
                       .build(*engine);
        auto *iCopy = new std::uint32_t[vCount];
        for (std::size_t i = 0; i < vCount; ++i)
            iCopy[i] = std::uint32_t(i);
        entry.ib->setBuffer(
            *engine,
            filament::IndexBuffer::BufferDescriptor(
                iCopy, vCount * sizeof(std::uint32_t),
                [](void *p, std::size_t, void *) { delete[] static_cast<std::uint32_t *>(p); }));

        const std::size_t triCount = vCount / 3;
        if (triCount > 0) {
            entry.wireIndexCount = std::uint32_t(triCount * 6);
            entry.wireIb = filament::IndexBuffer::Builder()
                               .indexCount(entry.wireIndexCount)
                               .bufferType(filament::IndexBuffer::IndexType::UINT)
                               .build(*engine);
            auto *wCopy = new std::uint32_t[entry.wireIndexCount];
            for (std::size_t t = 0; t < triCount; ++t) {
                std::uint32_t a = std::uint32_t(t * 3 + 0);
                std::uint32_t b = std::uint32_t(t * 3 + 1);
                std::uint32_t c = std::uint32_t(t * 3 + 2);
                wCopy[t * 6 + 0] = a; wCopy[t * 6 + 1] = b;
                wCopy[t * 6 + 2] = b; wCopy[t * 6 + 3] = c;
                wCopy[t * 6 + 4] = c; wCopy[t * 6 + 5] = a;
            }
            entry.wireIb->setBuffer(
                *engine, filament::IndexBuffer::BufferDescriptor(
                             wCopy, entry.wireIndexCount * sizeof(std::uint32_t),
                             [](void *p, std::size_t, void *) {
                                 delete[] static_cast<std::uint32_t *>(p);
                             }));
        }

        auto [ins, ok] = meshCache.emplace(meshPtr.get(), std::move(entry));
        return &ins->second;
    }

    void updatePostAndColorGrading(const SceneLighting &lighting) {
        if (!engine || !view)
            return;

        const PostSettings &p = lighting.post;
        const bool postChanged =
            !hasCachedPost || std::abs(cachedPost.exposure - p.exposure) > 1e-4f ||
            cachedPost.toneMap != p.toneMap ||
            std::abs(cachedPost.saturation - p.saturation) > 1e-4f ||
            std::abs(cachedPost.contrast - p.contrast) > 1e-4f ||
            std::abs(cachedPost.vibrance - p.vibrance) > 1e-4f ||
            std::abs(cachedPost.temperature - p.temperature) > 1e-4f ||
            std::abs(cachedPost.tint - p.tint) > 1e-4f;

        if (postChanged) {
            if (colorGrading) {
                engine->destroy(colorGrading);
                colorGrading = nullptr;
            }
            std::unique_ptr<filament::ToneMapper> tm;
            switch (p.toneMap) {
            case ToneMap::None: tm = std::make_unique<filament::LinearToneMapper>(); break;
            case ToneMap::Aces: tm = std::make_unique<filament::ACESToneMapper>(); break;
            case ToneMap::Neutral: tm = std::make_unique<filament::PBRNeutralToneMapper>(); break;
            case ToneMap::AgX:
            default: tm = std::make_unique<filament::AgxToneMapper>(); break;
            }
            colorGrading = filament::ColorGrading::Builder()
                               .toneMapper(tm.get())
                               .exposure(std::log2(std::max(0.05f, p.exposure)))
                               .contrast(p.contrast)
                               .vibrance(p.vibrance)
                               .saturation(p.saturation)
                               .whiteBalance(p.temperature, p.tint)
                               .build(*engine);
            view->setColorGrading(colorGrading);
            cachedPost = p;
            hasCachedPost = true;
        }

        filament::View::BloomOptions bloomOpts{};
        bloomOpts.enabled = p.bloom;
        bloomOpts.strength = p.bloomIntensity;
        bloomOpts.highlight = p.bloomThreshold;
        view->setBloomOptions(bloomOpts);

        filament::View::AmbientOcclusionOptions aoOpts{};
        aoOpts.enabled = p.ambientOcclusion;
        aoOpts.radius = p.aoRadius;
        aoOpts.intensity = p.aoIntensity;
        view->setAmbientOcclusionOptions(aoOpts);

        filament::View::DepthOfFieldOptions dofOpts{};
        dofOpts.enabled = p.dofEnabled;
        dofOpts.cocScale = p.dofBlurScale;
        if (camera && p.dofEnabled)
            camera->setFocusDistance(std::max(0.1f, p.dofFocusDistance));
        view->setDepthOfFieldOptions(dofOpts);

        filament::View::VignetteOptions vigOpts{};
        vigOpts.enabled = p.vignetteEnabled;
        vigOpts.midPoint = 0.5f;
        vigOpts.feather = std::clamp(p.vignetteStrength, 0.05f, 0.95f);
        view->setVignetteOptions(vigOpts);

        filament::View::ScreenSpaceReflectionsOptions ssrOpts{};
        ssrOpts.enabled = p.ssrEnabled;
        view->setScreenSpaceReflectionsOptions(ssrOpts);

        filament::View::FogOptions fogOpts{};
        fogOpts.enabled = lighting.heightFogDensity > 1e-4f;
        fogOpts.density = lighting.heightFogDensity;
        fogOpts.height = lighting.heightFogBase;
        fogOpts.heightFalloff = lighting.heightFogFalloff;
        fogOpts.color = toFil(lighting.heightFogColor);
        fogOpts.inScatteringStart = 8.0f;
        fogOpts.inScatteringSize = 32.0f;
        view->setFogOptions(fogOpts);

        view->setAntiAliasing(p.taaEnabled ? filament::View::AntiAliasing::FXAA
                                           : filament::View::AntiAliasing::FXAA);
        filament::View::TemporalAntiAliasingOptions taaOpts{};
        taaOpts.enabled = p.taaEnabled;
        view->setTemporalAntiAliasingOptions(taaOpts);
    }

    void syncCamera(const Camera &cam, const Projection &proj, std::uint32_t w, std::uint32_t h) {
        if (!camera)
            return;
        const double aspect = double(std::max(1u, w)) / double(std::max(1u, h));
        const double fovRad = 2.0 * std::atan(1.0 / std::max(0.05, proj.focal));
        const double fovDeg = fovRad * (180.0 / pi);
        camera->setProjection(fovDeg, aspect, proj.nearPlane, proj.farPlane,
                              filament::Camera::Fov::VERTICAL);

        Vec3 eye = cam.position;
        Vec3 center = eye + cam.forward();
        Vec3 up = cross(cam.right(), cam.forward());
        camera->lookAt({eye.x, eye.y, eye.z}, {center.x, center.y, center.z}, {up.x, up.y, up.z});
    }

    void syncSun(const SceneLighting &lighting, bool studioLookDev) {
        if (!engine || !scene)
            return;
        if (sunEnt.isNull())
            sunEnt = utils::EntityManager::get().create();

        Vec3 dir = unit(lighting.sunDirection, {-0.5f, 0.8f, 0.3f});
        filament::LightManager::ShadowOptions shOpts{};
        shOpts.mapSize = std::clamp(lighting.shadowResolution, 512u, 4096u);
        shOpts.shadowCascades = std::uint8_t(std::clamp(lighting.shadowCascades, 1, 4));
        shOpts.shadowFar = lighting.shadowFar;
        shOpts.stable = true;

        filament::LightManager::Builder(filament::LightManager::Type::SUN)
            .color(toFil(lighting.sunColor))
            .intensity(std::max(0.0f, lighting.sunIntensity) * (studioLookDev ? 90000.0f : 100000.0f))
            .direction({-dir.x, -dir.y, -dir.z})
            .castShadows(!studioLookDev && lighting.shadows)
            .shadowOptions(shOpts)
            .build(*engine, sunEnt);

        if (!sunInScene) {
            scene->addEntity(sunEnt);
            sunInScene = true;
        }
    }

    void syncEntities(const Scene &sosScene, ViewportShadingMode shading) {
        if (!engine || !scene)
            return;

        std::unordered_set<std::uint64_t> seen;
        auto &tm = engine->getTransformManager();
        filament::TextureSampler linearRepeat(
            filament::TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR,
            filament::TextureSampler::MagFilter::LINEAR,
            filament::TextureSampler::WrapMode::REPEAT);

        const Vec3 sunDir = unit(sosScene.lighting.sunDirection, {-0.5f, 0.8f, 0.3f});

        for (const auto &e : sosScene.entities()) {
            if (!e.active())
                continue;
            const auto *mc = e.tryGet<MeshComponent>();
            const auto *pl = e.tryGet<PointLightComponent>();
            const bool hasVisibleMesh = (mc && mc->visible && mc->asset && !mc->asset->empty());
            if (!hasVisibleMesh && !pl)
                continue;

            const std::uint64_t uuid = e.id();
            seen.insert(uuid);
            auto &se = entities[uuid];
            if (se.filEntity.isNull()) {
                se.filEntity = utils::EntityManager::get().create();
                filIdToUuid[se.filEntity.getId()] = uuid;
            }

            WorldTransform wt = sosScene.worldTransform(e, sosScene.interpolateTransforms);
            filament::math::mat4f modelMat = toFilMat4(wt);

            if (hasVisibleMesh) {
                GpuMeshEntry *gpu = getOrBuildMesh(mc->asset, mc->uvs);
                if (gpu) {
                    const MaterialAsset *mat = mc->material.get();
                    const filament::Material *proto = matPbr;
                    const bool isWire =
                        (shading == ViewportShadingMode::Wireframe && matWire && gpu->wireIb);
                    if (isWire) {
                        proto = matWire;
                    } else if (shading == ViewportShadingMode::Solid ||
                               shading == ViewportShadingMode::Wireframe) {
                        proto = matSolid ? matSolid : matPbr;
                    } else if (mat && mat->shadingModel == ShadingModel::StylizedToon && matToon) {
                        proto = matToon;
                    } else if (mat && mat->alphaMode == AlphaMode::Mask && matPbrMask) {
                        proto = matPbrMask;
                    } else if (mat && mat->alphaMode == AlphaMode::Blend && matPbrFade) {
                        proto = matPbrFade;
                    }

                    filament::MaterialInstance *oldMatInst = nullptr;
                    if (se.matProto != proto) {
                        oldMatInst = se.matInst;
                        se.matInst = proto ? proto->createInstance() : nullptr;
                        se.matProto = proto;
                    }

                    if (se.matInst) {
                        Vec3 baseCol = mat ? (mat->baseColor * mc->tint) : mc->tint;
                        float opacity = mat ? mat->opacity : 1.0f;
                        if (proto == matWire) {
                            se.matInst->setParameter(
                                "baseColor",
                                filament::math::float4{0.55f + baseCol.x * 0.45f,
                                                       0.60f + baseCol.y * 0.40f,
                                                       0.66f + baseCol.z * 0.34f, 1.0f});
                        } else if (proto == matSolid) {
                            se.matInst->setParameter(
                                "baseColor",
                                filament::math::float4{0.72f, 0.73f, 0.76f, 1.0f});
                        } else if (proto == matToon) {
                            filament::Texture *albedoTex =
                                (mat && mat->customAlbedo) ? getTexture(mat->customAlbedo)
                                : (mat && mat->texture != ProceduralTexture::None)
                                    ? getProceduralTexture(mat->texture)
                                    : ensureWhiteTex();
                            const bool hasAlb =
                                mat && (mat->customAlbedo || mat->texture != ProceduralTexture::None);
                            se.matInst->setParameter(
                                "baseColor",
                                filament::math::float4{baseCol.x, baseCol.y, baseCol.z, opacity});
                            se.matInst->setParameter("shadowTint", toFil(mat->shadowTint));
                            se.matInst->setParameter("sunDir", toFil(sunDir));
                            se.matInst->setParameter(
                                "sunColor",
                                toFil(sosScene.lighting.sunColor *
                                      std::max(0.2f, sosScene.lighting.sunIntensity)));
                            se.matInst->setParameter("toonSteps", float(mat->toonSteps));
                            se.matInst->setParameter("toonSmoothness", mat->toonSmoothness);
                            se.matInst->setParameter("rimColor", toFil(mat->rimColor));
                            se.matInst->setParameter("rimStrength", mat->rimStrength);
                            se.matInst->setParameter("rimPower", mat->rimPower);
                            se.matInst->setParameter("clearCoat", mat->clearCoat);
                            se.matInst->setParameter("uvScale", mat->uvScale);
                            se.matInst->setParameter("hasAlbedoMap", hasAlb ? 1.0f : 0.0f);
                            se.matInst->setParameter("albedoMap", albedoTex, linearRepeat);
                        } else {
                            filament::Texture *albedoTex =
                                (mat && mat->customAlbedo) ? getTexture(mat->customAlbedo)
                                : (mat && mat->texture != ProceduralTexture::None)
                                    ? getProceduralTexture(mat->texture)
                                    : ensureWhiteTex();
                            const bool hasAlb =
                                mat && (mat->customAlbedo || mat->texture != ProceduralTexture::None);
                            filament::Texture *normTex =
                                (mat && mat->customNormal) ? getTexture(mat->customNormal)
                                                           : ensureWhiteTex();
                            filament::Texture *mrTex =
                                (mat && mat->customRoughness) ? getTexture(mat->customRoughness)
                                                              : ensureWhiteTex();
                            filament::Texture *aoTex =
                                (mat && mat->customAo) ? getTexture(mat->customAo) : ensureWhiteTex();
                            filament::Texture *emTex =
                                (mat && mat->customEmissive) ? getTexture(mat->customEmissive)
                                                             : ensureWhiteTex();

                            float emStr = mat ? std::max(mat->emission, mc->emission) : mc->emission;
                            Vec3 emCol = mat ? mat->emissiveColor : Vec3{1, 1, 1};

                            se.matInst->setParameter(
                                "baseColor",
                                filament::math::float4{baseCol.x, baseCol.y, baseCol.z, opacity});
                            se.matInst->setParameter("metallic", mat ? mat->metallic : 0.0f);
                            se.matInst->setParameter("roughness", mat ? mat->roughness : 0.8f);
                            se.matInst->setParameter("reflectance", mat ? mat->reflectance : 0.5f);
                            se.matInst->setParameter("clearCoat", mat ? mat->clearCoat : 0.0f);
                            se.matInst->setParameter("clearCoatRoughness",
                                                     mat ? mat->clearCoatRoughness : 0.1f);
                            se.matInst->setParameter(
                                "emissive", filament::math::float4{emCol.x, emCol.y, emCol.z, emStr});
                            se.matInst->setParameter("normalScale", mat ? mat->normalStrength : 1.0f);
                            se.matInst->setParameter("aoStrength", mat ? mat->aoStrength : 1.0f);
                            se.matInst->setParameter("uvScale", mat ? mat->uvScale : 1.0f);
                            se.matInst->setParameter("hasAlbedoMap", hasAlb ? 1.0f : 0.0f);
                            se.matInst->setParameter("hasNormalMap",
                                                     (mat && mat->customNormal) ? 1.0f : 0.0f);
                            se.matInst->setParameter("hasMrMap",
                                                     (mat && mat->customRoughness) ? 1.0f : 0.0f);
                            se.matInst->setParameter("hasAoMap",
                                                     (mat && mat->customAo) ? 1.0f : 0.0f);
                            se.matInst->setParameter("hasEmissiveMap",
                                                     (mat && mat->customEmissive) ? 1.0f : 0.0f);
                            se.matInst->setParameter(
                                "mrPacked",
                                (mat && mat->metallicRoughnessPacked) ? 1.0f : 0.0f);
                            se.matInst->setParameter("albedoMap", albedoTex, linearRepeat);
                            se.matInst->setParameter("normalMap", normTex, linearRepeat);
                            se.matInst->setParameter("mrMap", mrTex, linearRepeat);
                            se.matInst->setParameter("aoMap", aoTex, linearRepeat);
                            se.matInst->setParameter("emissiveMap", emTex, linearRepeat);
                        }

                        filament::RenderableManager::Builder(1)
                            .boundingBox(gpu->aabb)
                            .material(0, se.matInst)
                            .geometry(0,
                                      isWire ? filament::RenderableManager::PrimitiveType::LINES
                                             : filament::RenderableManager::PrimitiveType::TRIANGLES,
                                      gpu->vb, isWire ? gpu->wireIb : gpu->ib, 0,
                                      isWire ? gpu->wireIndexCount : gpu->indexCount)
                            .culling(!(isWire || (mat && mat->doubleSided)))
                            .castShadows(!isWire && mc->castsShadow)
                            .receiveShadows(!isWire)
                            .build(*engine, se.filEntity);
                        ++stats.drawCalls;
                        stats.triangles += gpu->indexCount / 3u;
                    }
                    if (oldMatInst)
                        engine->destroy(oldMatInst);
                }
            } else if (pl) {
                se.isLight = true;
                auto ltype = pl->isSpot() ? filament::LightManager::Type::FOCUSED_SPOT
                                          : filament::LightManager::Type::POINT;
                auto lb = filament::LightManager::Builder(ltype)
                              .color(toFil(pl->color))
                              .intensity(std::max(0.0f, pl->intensity) * 2500.0f)
                              .falloff(std::max(0.1f, pl->range))
                              .castShadows(pl->castsShadow);
                if (pl->isSpot()) {
                    float innerRad = std::acos(std::clamp(pl->innerConeCos, -1.0f, 1.0f));
                    float outerRad = std::acos(std::clamp(pl->outerConeCos, -1.0f, 1.0f));
                    lb.spotLightCone(innerRad, std::max(innerRad + 0.02f, outerRad));
                    Vec3 d = unit(pl->direction, {0, -1, 0});
                    lb.direction({d.x, d.y, d.z});
                }
                lb.build(*engine, se.filEntity);
            }

            auto ti = tm.getInstance(se.filEntity);
            if (!ti)
                tm.create(se.filEntity, {}, modelMat);
            else
                tm.setTransform(ti, modelMat);

            if (!se.inScene) {
                scene->addEntity(se.filEntity);
                se.inScene = true;
            }
        }

        for (auto it = entities.begin(); it != entities.end();) {
            if (!seen.count(it->first)) {
                auto &se = it->second;
                if (se.inScene && !se.filEntity.isNull())
                    scene->remove(se.filEntity);
                if (!se.filEntity.isNull()) {
                    filIdToUuid.erase(se.filEntity.getId());
                    engine->destroy(se.filEntity);
                    utils::EntityManager::get().destroy(se.filEntity);
                }
                if (se.matInst)
                    engine->destroy(se.matInst);
                it = entities.erase(it);
            } else {
                ++it;
            }
        }
    }

    void ensureRenderTarget(std::uint32_t w, std::uint32_t h) {
        w = std::max(1u, w);
        h = std::max(1u, h);
        if (renderTarget && rtW == w && rtH == h)
            return;

        if (renderTarget) {
            engine->destroy(renderTarget);
            renderTarget = nullptr;
        }
        if (rtColor) {
            engine->destroy(rtColor);
            rtColor = nullptr;
        }
        if (rtDepth) {
            engine->destroy(rtDepth);
            rtDepth = nullptr;
        }

        rtColor = filament::Texture::Builder()
                      .width(w)
                      .height(h)
                      .levels(1)
                      .usage(filament::Texture::Usage::COLOR_ATTACHMENT |
                             filament::Texture::Usage::SAMPLEABLE)
                      .format(filament::Texture::InternalFormat::RGBA8)
                      .build(*engine);
        rtDepth = filament::Texture::Builder()
                      .width(w)
                      .height(h)
                      .levels(1)
                      .usage(filament::Texture::Usage::DEPTH_ATTACHMENT)
                      .format(filament::Texture::InternalFormat::DEPTH24)
                      .build(*engine);
        renderTarget = filament::RenderTarget::Builder()
                           .texture(filament::RenderTarget::AttachmentPoint::COLOR, rtColor)
                           .texture(filament::RenderTarget::AttachmentPoint::DEPTH, rtDepth)
                           .build(*engine);
        rtW = w;
        rtH = h;
    }

    void cleanup() {
        if (!engine)
            return;
        if (gltf) {
            gltf->clear();
            gltf.reset();
        }
        if (terrain) {
            terrain->clear();
            terrain.reset();
        }
        if (debug) {
            debug->clear();
            debug.reset();
        }
        if (hud) {
            hud->clear();
            hud.reset();
        }
        if (ibl) {
            ibl->clear();
            ibl.reset();
        }

        for (auto &[id, se] : entities) {
            if (se.inScene && scene && !se.filEntity.isNull())
                scene->remove(se.filEntity);
            if (!se.filEntity.isNull()) {
                engine->destroy(se.filEntity);
                utils::EntityManager::get().destroy(se.filEntity);
            }
            if (se.matInst)
                engine->destroy(se.matInst);
        }
        entities.clear();
        filIdToUuid.clear();

        if (sunInScene && scene && !sunEnt.isNull())
            scene->remove(sunEnt);
        if (!sunEnt.isNull()) {
            engine->destroy(sunEnt);
            utils::EntityManager::get().destroy(sunEnt);
            sunEnt = {};
            sunInScene = false;
        }

        for (auto &[ptr, gm] : meshCache) {
            if (gm.vb) engine->destroy(gm.vb);
            if (gm.ib) engine->destroy(gm.ib);
            if (gm.wireIb) engine->destroy(gm.wireIb);
        }
        meshCache.clear();

        for (auto &[ptr, tex] : texCache)
            engine->destroy(tex);
        texCache.clear();
        for (auto &[k, tex] : procTexCache)
            engine->destroy(tex);
        procTexCache.clear();
        if (whiteTex) {
            engine->destroy(whiteTex);
            whiteTex = nullptr;
        }

        for (filament::Material *m : {matPbr, matPbrMask, matPbrFade, matToon, matSolid, matWire,
                                      matTerrain, matDebug, matDebugXray}) {
            if (m) engine->destroy(m);
        }
        matPbr = matPbrMask = matPbrFade = matToon = matSolid = matWire = matTerrain = matDebug =
            matDebugXray = nullptr;

        if (renderTarget) {
            engine->destroy(renderTarget);
            renderTarget = nullptr;
        }
        if (rtColor) {
            engine->destroy(rtColor);
            rtColor = nullptr;
        }
        if (rtDepth) {
            engine->destroy(rtDepth);
            rtDepth = nullptr;
        }
        if (colorGrading) {
            engine->destroy(colorGrading);
            colorGrading = nullptr;
        }

        if (overlayView) {
            engine->destroy(overlayView);
            overlayView = nullptr;
        }
        if (overlayScene) {
            engine->destroy(overlayScene);
            overlayScene = nullptr;
        }
        if (overlayCamera) {
            engine->destroyCameraComponent(overlayCameraEnt);
            utils::EntityManager::get().destroy(overlayCameraEnt);
            overlayCamera = nullptr;
        }

        if (view) {
            engine->destroy(view);
            view = nullptr;
        }
        if (scene) {
            engine->destroy(scene);
            scene = nullptr;
        }
        if (camera) {
            engine->destroyCameraComponent(cameraEnt);
            utils::EntityManager::get().destroy(cameraEnt);
            camera = nullptr;
        }
        if (swapChain) {
            engine->destroy(swapChain);
            swapChain = nullptr;
        }
        if (renderer) {
            engine->destroy(renderer);
            renderer = nullptr;
        }
        filament::Engine::destroy(&engine);
        engine = nullptr;
    }
};

FilamentRenderer::FilamentRenderer(const FilamentRendererConfig &cfg) : impl_(std::make_unique<Impl>()) {
    impl_->swapW = std::max(1u, cfg.width);
    impl_->swapH = std::max(1u, cfg.height);
    impl_->headlessOffscreen = cfg.headlessOffscreen;

    filament::Engine::Backend primary = filament::Engine::Backend::OPENGL;
#if defined(__APPLE__)
    primary = cfg.preferOpenGl ? filament::Engine::Backend::OPENGL
                               : filament::Engine::Backend::METAL;
#else
    primary = cfg.preferOpenGl ? filament::Engine::Backend::OPENGL
                               : filament::Engine::Backend::VULKAN;
#endif

    filament::Engine::Config engineCfg;
    engineCfg.driverHandleArenaSizeMB = 16;
    impl_->engine = filament::Engine::Builder().backend(primary).config(&engineCfg).build();
    if (!impl_->engine && primary != filament::Engine::Backend::OPENGL) {
        Log::warn("FilamentRenderer: primary backend failed, falling back to OpenGL.");
        impl_->engine = filament::Engine::Builder()
                            .backend(filament::Engine::Backend::OPENGL)
                            .config(&engineCfg)
                            .build();
    }
    if (!impl_->engine) {
        Log::error("FilamentRenderer: failed to create filament::Engine.");
        return;
    }

    auto *eng = impl_->engine;
    impl_->renderer = eng->createRenderer();
    impl_->renderer->setClearOptions({.clearColor = {0.04f, 0.05f, 0.06f, 1.0f}, .clear = true});
    if (cfg.nativeWindow) {
        impl_->swapChain = eng->createSwapChain(cfg.nativeWindow);
    } else {
        impl_->swapChain = eng->createSwapChain(impl_->swapW, impl_->swapH);
    }

    impl_->scene = eng->createScene();
    impl_->view = eng->createView();
    impl_->cameraEnt = utils::EntityManager::get().create();
    impl_->camera = eng->createCamera(impl_->cameraEnt);
    impl_->view->setScene(impl_->scene);
    impl_->view->setCamera(impl_->camera);
    impl_->view->setViewport({0, 0, impl_->swapW, impl_->swapH});

    impl_->overlayScene = eng->createScene();
    impl_->overlayView = eng->createView();
    impl_->overlayCameraEnt = utils::EntityManager::get().create();
    impl_->overlayCamera = eng->createCamera(impl_->overlayCameraEnt);
    impl_->overlayView->setScene(impl_->overlayScene);
    impl_->overlayView->setCamera(impl_->overlayCamera);
    impl_->overlayView->setPostProcessingEnabled(false);
    impl_->overlayView->setShadowingEnabled(false);
    impl_->overlayView->setViewport({0, 0, impl_->swapW, impl_->swapH});

    std::filesystem::path matDir = AssetPaths::utf8ToPath(cfg.materialsDir);
    if (!std::filesystem::exists(matDir / "sos_standard_pbr.filamat")) {
        for (const auto &cand : {std::filesystem::current_path() / "build" / "Release" / "materials",
                                 std::filesystem::current_path() / "build" / "materials",
                                 std::filesystem::current_path() / "materials"}) {
            if (std::filesystem::exists(cand / "sos_standard_pbr.filamat")) {
                matDir = cand;
                break;
            }
        }
    }
    impl_->matPbr = loadMat(*eng, matDir, "sos_standard_pbr.filamat");
    impl_->matPbrMask = loadMat(*eng, matDir, "sos_standard_pbr_mask.filamat");
    impl_->matPbrFade = loadMat(*eng, matDir, "sos_standard_pbr_fade.filamat");
    impl_->matToon = loadMat(*eng, matDir, "sos_stylized_toon.filamat");
    impl_->matSolid = loadMat(*eng, matDir, "sos_solid_matcap.filamat");
    impl_->matWire = loadMat(*eng, matDir, "sos_wireframe.filamat");
    impl_->matTerrain = loadMat(*eng, matDir, "sos_terrain_4layer.filamat");
    impl_->matDebug = loadMat(*eng, matDir, "sos_debug_line.filamat");
    impl_->matDebugXray = loadMat(*eng, matDir, "sos_debug_line_xray.filamat");

    impl_->ibl = std::make_unique<IblManager>();
    impl_->ibl->init(eng);

    impl_->gltf = std::make_unique<GltfManager>();
    impl_->gltf->init(eng, impl_->scene);

    impl_->terrain = std::make_unique<TerrainRenderer>();
    impl_->terrain->init(eng, impl_->scene, impl_->matTerrain, impl_->matWire);

    impl_->debug = std::make_unique<DebugRenderer>();
    impl_->debug->init(eng, impl_->scene, impl_->matDebug, impl_->matDebugXray);

    const std::string uiMat = AssetPaths::pathToUtf8(matDir / "sos_ui_sdf.filamat");
    if (std::filesystem::exists(AssetPaths::utf8ToPath(uiMat))) {
        impl_->hud = std::make_unique<FilamentHudRenderer>(*eng, uiMat);
    }
}

FilamentRenderer::~FilamentRenderer() {
    shutdown();
}

void FilamentRenderer::shutdown() {
    if (impl_)
        impl_->cleanup();
}

bool FilamentRenderer::valid() const {
    return impl_ && impl_->engine && impl_->renderer && impl_->swapChain && impl_->view;
}

std::string FilamentRenderer::backendName() const {
    if (!impl_ || !impl_->engine)
        return "None";
    switch (impl_->engine->getBackend()) {
    case filament::Engine::Backend::VULKAN: return "Vulkan";
    case filament::Engine::Backend::METAL: return "Metal";
    case filament::Engine::Backend::OPENGL: return "OpenGL";
    default: return "Unknown";
    }
}

filament::Engine *FilamentRenderer::engine() const { return impl_ ? impl_->engine : nullptr; }
filament::Renderer *FilamentRenderer::renderer() const { return impl_ ? impl_->renderer : nullptr; }
filament::SwapChain *FilamentRenderer::swapChain() const { return impl_ ? impl_->swapChain : nullptr; }
filament::View *FilamentRenderer::overlayView() const { return impl_ ? impl_->overlayView : nullptr; }
FilamentHudRenderer *FilamentRenderer::hud() const { return impl_ ? impl_->hud.get() : nullptr; }

void FilamentRenderer::resizeSwapChain(std::uint32_t width, std::uint32_t height) {
    impl_->swapW = std::max(1u, width);
    impl_->swapH = std::max(1u, height);
    if (impl_->engine && impl_->headlessOffscreen && impl_->swapChain) {
        impl_->engine->destroy(impl_->swapChain);
        impl_->swapChain = impl_->engine->createSwapChain(impl_->swapW, impl_->swapH);
    }
}

bool FilamentRenderer::renderScene(
    const Scene &scene, const Camera &cam, const Projection &proj, const FrameSize &frame,
    float dt, ViewportShadingMode shading, const DebugDraw *dbg,
    const std::function<void(filament::View &, FilamentHudRenderer &)> &hudCb) {
    if (!valid())
        return false;

    const std::uint32_t w = std::max(1u, frame.drawable.x);
    const std::uint32_t h = std::max(1u, frame.drawable.y);
    const bool studioLookDev = (shading == ViewportShadingMode::MaterialPreview);

    impl_->view->setRenderTarget(nullptr);
    impl_->view->setViewport({0, 0, w, h});
    impl_->overlayView->setViewport({0, 0, w, h});

    impl_->stats = {};
    const bool isWireframe = (shading == ViewportShadingMode::Wireframe);
    impl_->syncCamera(cam, proj, w, h);
    impl_->ibl->sync(impl_->scene, scene.lighting, studioLookDev);
    impl_->syncSun(scene.lighting, studioLookDev);
    impl_->updatePostAndColorGrading(scene.lighting);
    impl_->syncEntities(scene, shading);
    impl_->gltf->syncAndAnimate(scene, dt);
    impl_->terrain->sync(
        scene,
        [&](const TerrainLayer &ly) {
            if (ly.customAlbedo && ly.customAlbedo->valid())
                return impl_->getTexture(ly.customAlbedo);
            if (ly.texture != ProceduralTexture::None)
                return impl_->getProceduralTexture(ly.texture);
            return impl_->ensureWhiteTex();
        },
        isWireframe);
    impl_->terrain->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    impl_->gltf->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    if (dbg)
        impl_->debug->uploadAndSync(*dbg);

    if (hudCb && impl_->hud)
        hudCb(*impl_->overlayView, *impl_->hud);

    if (!impl_->renderer->beginFrame(impl_->swapChain))
        return true; // Frame skipped cleanly by Filament swapchain/pacing
    impl_->renderer->render(impl_->view);
    if (hudCb && impl_->hud)
        impl_->renderer->render(impl_->overlayView);
    impl_->renderer->endFrame();
    return true;
}

filament::Texture *FilamentRenderer::renderSceneToTexture(const Scene &scene, const Camera &cam,
                                                          const Projection &proj,
                                                          std::uint32_t width,
                                                          std::uint32_t height, float dt,
                                                          ViewportShadingMode shading,
                                                          const DebugDraw *dbg) {
    if (!valid())
        return nullptr;
    width = std::max(1u, width);
    height = std::max(1u, height);
    const bool studioLookDev = (shading == ViewportShadingMode::MaterialPreview);

    impl_->ensureRenderTarget(width, height);
    impl_->view->setRenderTarget(impl_->renderTarget);
    impl_->view->setViewport({0, 0, width, height});

    impl_->stats = {};
    const bool isWireframe = (shading == ViewportShadingMode::Wireframe);
    impl_->syncCamera(cam, proj, width, height);
    impl_->ibl->sync(impl_->scene, scene.lighting, studioLookDev);
    impl_->syncSun(scene.lighting, studioLookDev);
    impl_->updatePostAndColorGrading(scene.lighting);
    impl_->syncEntities(scene, shading);
    impl_->gltf->syncAndAnimate(scene, dt);
    impl_->terrain->sync(
        scene,
        [&](const TerrainLayer &ly) {
            if (ly.customAlbedo && ly.customAlbedo->valid())
                return impl_->getTexture(ly.customAlbedo);
            if (ly.texture != ProceduralTexture::None)
                return impl_->getProceduralTexture(ly.texture);
            return impl_->ensureWhiteTex();
        },
        isWireframe);
    impl_->terrain->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    impl_->gltf->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    if (dbg)
        impl_->debug->uploadAndSync(*dbg);

    impl_->renderer->renderStandaloneView(impl_->view);
    return impl_->rtColor;
}

bool FilamentRenderer::presentOverlay(
    const FrameSize &frame,
    const std::function<void(filament::View &, FilamentHudRenderer &)> &hudCb,
    const std::function<void()> &afterRender) {
    if (!valid())
        return false;
    const std::uint32_t w = std::max(1u, frame.drawable.x);
    const std::uint32_t h = std::max(1u, frame.drawable.y);
    impl_->overlayView->setViewport({0, 0, w, h});
    if (hudCb && impl_->hud)
        hudCb(*impl_->overlayView, *impl_->hud);
    if (!impl_->renderer->beginFrame(impl_->swapChain))
        return true;
    impl_->renderer->render(impl_->overlayView);
    if (afterRender)
        afterRender();
    impl_->renderer->endFrame();
    return true;
}

std::uint64_t FilamentRenderer::pickEntity(std::uint32_t x, std::uint32_t y) {
    if (!valid() || !impl_->view)
        return 0;
    impl_->view->pick(x, y, [this](filament::View::PickingQueryResult const &res) {
        auto it = impl_->filIdToUuid.find(res.renderable.getId());
        impl_->lastPickedUuid = (it != impl_->filIdToUuid.end()) ? it->second : 0;
    });
    return impl_->lastPickedUuid;
}

std::vector<std::string> FilamentRenderer::gltfAnimationNames(const std::string &path) const {
    return impl_ && impl_->gltf ? impl_->gltf->animationNames(path) : std::vector<std::string>{};
}

RenderStats FilamentRenderer::lastStats() const {
    return impl_ ? impl_->stats : RenderStats{};
}

} // namespace sos
