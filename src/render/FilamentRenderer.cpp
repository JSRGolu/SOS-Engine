#include "render/FilamentRenderer.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "core/Profile.hpp"
#include "render/DebugRenderer.hpp"
#include "render/FilamentHudRenderer.hpp"
#include "render/FilamentMath.hpp"
#include "render/GltfManager.hpp"
#include "render/IblManager.hpp"
#include "render/TerrainRenderer.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/TrailComponent.hpp"
#include <filament/Camera.h>
#include <filament/ColorGrading.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/InstanceBuffer.h>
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
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace sos {
namespace {

struct PbrVertex {
    float px, py, pz;
    float u, v;
    filament::math::quatf tangent;
};

struct VfxVertex {
    float px, py, pz;
    float r, g, b, a;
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

struct CachedTextureEntry {
    std::weak_ptr<const TextureImage> weak;
    filament::Texture *tex = nullptr;
    unsigned width = 0;
    unsigned height = 0;
    bool srgb = true;
};

struct MeshCacheKey {
    std::uintptr_t meshPtr = 0;
    std::uintptr_t uvPtr = 0;
    bool operator==(const MeshCacheKey &o) const = default;
};

struct MeshCacheKeyHash {
    std::size_t operator()(const MeshCacheKey &k) const noexcept {
        std::size_t h1 = std::hash<std::uintptr_t>{}(k.meshPtr);
        std::size_t h2 = std::hash<std::uintptr_t>{}(k.uvPtr);
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL + 0x9e3779b9ULL + (h1 << 6) + (h1 >> 2));
    }
};

struct GpuMeshEntry {
    filament::VertexBuffer *vb = nullptr;
    filament::IndexBuffer *ib = nullptr;
    filament::IndexBuffer *wireIb = nullptr;
    std::uint32_t indexCount = 0;
    std::uint32_t wireIndexCount = 0;
    filament::Box aabb{};
    std::weak_ptr<const Mesh> meshWeak;
    std::weak_ptr<const std::vector<float>> uvWeak;
    std::size_t vertexCount = 0;
};

struct MeshMaterialSnapshot {
    ViewportShadingMode shading = ViewportShadingMode::Rendered;
    const filament::Material *proto = nullptr;
    Vec3 baseColor{1, 1, 1};
    float opacity = 1.0f;
    float metallic = 0.0f;
    float roughness = 0.8f;
    float reflectance = 0.5f;
    float clearCoat = 0.0f;
    float clearCoatRoughness = 0.1f;
    Vec3 emissiveColor{1, 1, 1};
    float emissiveStrength = 0.0f;
    float normalScale = 1.0f;
    float aoStrength = 1.0f;
    float uvScale = 1.0f;
    bool doubleSided = false;
    bool hasAlbedoMap = false;
    bool hasNormalMap = false;
    bool hasMrMap = false;
    bool hasAoMap = false;
    bool hasEmissiveMap = false;
    bool mrPacked = false;
    const filament::Texture *albedoTex = nullptr;
    const filament::Texture *normalTex = nullptr;
    const filament::Texture *mrTex = nullptr;
    const filament::Texture *aoTex = nullptr;
    const filament::Texture *emissiveTex = nullptr;

    Vec3 shadowTint{0.35f, 0.30f, 0.45f};
    Vec3 sunDir{};
    Vec3 sunColor{};
    float toonSteps = 3.0f;
    float toonSmoothness = 0.08f;
    Vec3 rimColor{1, 1, 1};
    float rimStrength = 0.0f;
    float rimPower = 3.0f;

    bool operator==(const MeshMaterialSnapshot &o) const = default;
};

struct LightSnapshot {
    bool isSpot = false;
    Vec3 color{1, 1, 1};
    float intensity = 0.0f;
    float range = 8.0f;
    Vec3 direction{0, -1, 0};
    float innerConeCos = -1.0f;
    float outerConeCos = -1.0f;
    bool castsShadow = false;
    bool operator==(const LightSnapshot &o) const = default;
};

struct SunSnapshot {
    Vec3 sunDirection{};
    Vec3 sunColor{};
    float sunIntensity = 0.0f;
    bool shadows = true;
    unsigned shadowResolution = 1024;
    int shadowCascades = 4;
    float shadowFar = 120.0f;
    bool studioLookDev = false;
    bool operator==(const SunSnapshot &o) const = default;
};

struct FogSnapshot {
    float density = 0.0f;
    float base = 0.0f;
    float falloff = 0.2f;
    Vec3 color{0.58f, 0.66f, 0.74f};
    bool operator==(const FogSnapshot &o) const = default;
};

struct AaSnapshot {
    bool fxaa = true;
    bool msaa = false;
    int msaaSamples = 4;
    bool taa = false;
    bool operator==(const AaSnapshot &o) const = default;
};

struct SyncedEntity {
    utils::Entity meshEntity{};
    bool meshInScene = false;
    bool hasBuiltMesh = false;
    filament::MaterialInstance *matInst = nullptr;
    const filament::Material *matProto = nullptr;
    const filament::VertexBuffer *boundVb = nullptr;
    const filament::IndexBuffer *boundIb = nullptr;
    bool boundWire = false;
    bool boundCastsShadow = false;
    MeshMaterialSnapshot matSnap{};
    bool hasMatSnap = false;
    bool hasLastMeshMat4 = false;
    WorldTransform lastMeshWt{};

    utils::Entity lightEntity{};
    bool lightInScene = false;
    bool hasBuiltLight = false;
    LightSnapshot lightSnap{};
    bool hasLastLightMat4 = false;
    WorldTransform lastLightWt{};
};

struct InstancedBatch {
    utils::Entity entity{};
    filament::InstanceBuffer *instanceBuffer = nullptr;
    std::size_t capacity = 0;
    std::size_t count = 0;
    bool inScene = false;
};

struct SyncedInstancedEntity {
    filament::MaterialInstance *matInst = nullptr;
    const filament::Material *matProto = nullptr;
    MeshMaterialSnapshot matSnap{};
    bool hasMatSnap = false;
    const filament::VertexBuffer *boundVb = nullptr;
    const filament::IndexBuffer *boundIb = nullptr;
    bool boundWire = false;
    bool boundCastsShadow = false;
    bool boundDoubleSided = false;
    std::size_t boundTotalInstances = 0;
    std::uint32_t boundTriCountPerInstance = 0;
    std::vector<InstancedBatch> batches;
};

struct DynamicVfxBatch {
    utils::Entity entity{};
    filament::VertexBuffer *vb = nullptr;
    filament::IndexBuffer *ib = nullptr;
    filament::MaterialInstance *matInst = nullptr;
    std::size_t capVerts = 0;
    std::size_t capIndices = 0;
    bool inScene = false;
};

struct PickState {
    std::mutex mtx;
    std::unordered_map<std::uint32_t, std::uint64_t> filIdToUuid;
    std::unordered_map<std::uint32_t, std::uint64_t> gltfFilIdToUuid;
    std::atomic<std::uint64_t> lastPickedUuid{0};
    std::atomic<bool> alive{true};
};

bool worldTransformEqual(const WorldTransform &a, const WorldTransform &b) {
    return a.position == b.position && a.col0 == b.col0 && a.col1 == b.col1 && a.col2 == b.col2;
}

filament::math::mat4f instanceLocalToFilMat4(const MeshInstance &mi) {
    const glm::mat3 r = glm::mat3_cast(eulerToQuat(mi.rotation));
    WorldTransform wt{mi.position, r[0] * mi.scale.x, r[1] * mi.scale.y, r[2] * mi.scale.z};
    return toFilMat4(wt);
}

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
    PostSettings cachedColorPost{};
    bool hasCachedColorPost = false;
    PostSettings cachedFxPost{};
    bool hasCachedFxPost = false;
    FogSnapshot cachedFog{};
    bool hasCachedFog = false;
    AaSnapshot cachedAa{};
    bool hasCachedAa = false;
    bool hasAaOverride = false;
    AaSnapshot aaOverride{};
    float renderScale = 1.0f;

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
    std::unordered_map<std::string, filament::Material *> customMaterials;

    // Sun light
    utils::Entity sunEnt{};
    bool sunInScene = false;
    SunSnapshot cachedSun{};
    bool hasCachedSun = false;

    // Subsystems
    std::unique_ptr<IblManager> ibl;
    std::unique_ptr<GltfManager> gltf;
    std::unique_ptr<TerrainRenderer> terrain;
    std::unique_ptr<DebugRenderer> debug;
    std::unique_ptr<FilamentHudRenderer> hud;

    // Caches & Dynamic Batches
    filament::Texture *whiteTex = nullptr;
    std::unordered_map<std::uintptr_t, CachedTextureEntry> texCache;
    std::unordered_map<std::uint32_t, filament::Texture *> procTexCache;
    std::unordered_map<MeshCacheKey, GpuMeshEntry, MeshCacheKeyHash> meshCache;
    std::unordered_map<std::uint64_t, SyncedEntity> entities;
    std::unordered_map<std::uint64_t, SyncedInstancedEntity> instancedEntities;
    DynamicVfxBatch particleBatch{};
    DynamicVfxBatch trailBatch{};

    std::shared_ptr<PickState> pickState = std::make_shared<PickState>();
    RenderStats stats{};
    std::uint32_t swapW = 1280;
    std::uint32_t swapH = 720;
    bool headlessOffscreen = false;

    void registerPickEntity(const utils::Entity &e, std::uint64_t uuid) {
        if (e.isNull())
            return;
        std::lock_guard<std::mutex> lock(pickState->mtx);
        pickState->filIdToUuid[e.getId()] = uuid;
    }

    void unregisterPickEntity(const utils::Entity &e) {
        if (e.isNull())
            return;
        std::lock_guard<std::mutex> lock(pickState->mtx);
        pickState->filIdToUuid.erase(e.getId());
    }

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
        const std::uintptr_t key = reinterpret_cast<std::uintptr_t>(img.get());
        auto it = texCache.find(key);
        if (it != texCache.end()) {
            if (auto locked = it->second.weak.lock();
                locked && locked.get() == img.get() && it->second.width == img->width &&
                it->second.height == img->height && it->second.srgb == img->srgb) {
                return it->second.tex;
            }
            if (it->second.tex)
                engine->destroy(it->second.tex);
            texCache.erase(it);
        }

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
        texCache.emplace(key, CachedTextureEntry{img, tex, img->width, img->height, img->srgb});
        return tex;
    }

    filament::Texture *getProceduralTexture(ProceduralTexture pt) {
        if (pt == ProceduralTexture::None || !engine)
            return ensureWhiteTex();
        const std::uint32_t key = std::uint32_t(pt);
        auto it = procTexCache.find(key);
        if (it != procTexCache.end())
            return it->second;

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

    void destroyGpuMeshEntry(GpuMeshEntry &gm) {
        if (!engine)
            return;
        if (gm.vb) {
            engine->destroy(gm.vb);
            gm.vb = nullptr;
        }
        if (gm.ib) {
            engine->destroy(gm.ib);
            gm.ib = nullptr;
        }
        if (gm.wireIb) {
            engine->destroy(gm.wireIb);
            gm.wireIb = nullptr;
        }
    }

    void pruneCaches() {
        if (!engine)
            return;
        for (auto it = texCache.begin(); it != texCache.end();) {
            if (it->second.weak.expired()) {
                if (it->second.tex)
                    engine->destroy(it->second.tex);
                it = texCache.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = meshCache.begin(); it != meshCache.end();) {
            const bool meshGone = it->second.meshWeak.expired();
            const bool uvGone = (it->first.uvPtr != 0) && it->second.uvWeak.expired();
            if (meshGone || uvGone) {
                destroyGpuMeshEntry(it->second);
                it = meshCache.erase(it);
            } else {
                ++it;
            }
        }
    }

    GpuMeshEntry *getOrBuildMesh(const std::shared_ptr<const Mesh> &meshPtr,
                                 const UvAsset &uvPtr) {
        if (!meshPtr || meshPtr->empty() || !engine)
            return nullptr;
        const MeshCacheKey key{reinterpret_cast<std::uintptr_t>(meshPtr.get()),
                               reinterpret_cast<std::uintptr_t>(uvPtr.get())};
        auto it = meshCache.find(key);
        if (it != meshCache.end()) {
            auto mLock = it->second.meshWeak.lock();
            const bool uvValid =
                (key.uvPtr == 0) || (!it->second.uvWeak.expired() && it->second.uvWeak.lock().get() == uvPtr.get());
            if (mLock && mLock.get() == meshPtr.get() && uvValid &&
                it->second.vertexCount == meshPtr->size()) {
                return &it->second;
            }
            destroyGpuMeshEntry(it->second);
            meshCache.erase(it);
        }

        const auto &src = *meshPtr;
        const std::size_t vCount = src.size();
        const std::size_t triCount = vCount / 3;
        const bool hasUvs = uvPtr && uvPtr->size() == vCount * 2;

        std::vector<filament::math::float3> positions(vCount);
        std::vector<filament::math::float3> normals(vCount);
        std::vector<filament::math::float2> uvs2(vCount);
        std::vector<filament::math::quatf> quats(vCount);

        Vec3 bMin{1e9f, 1e9f, 1e9f}, bMax{-1e9f, -1e9f, -1e9f};
        for (std::size_t i = 0; i < vCount; ++i) {
            const auto &v = src[i];
            positions[i] = {v.x, v.y, v.z};
            normals[i] = {v.nx, v.ny, v.nz};
            if (hasUvs)
                uvs2[i] = {(*uvPtr)[i * 2 + 0], (*uvPtr)[i * 2 + 1]};
            bMin.x = std::min(bMin.x, v.x);
            bMin.y = std::min(bMin.y, v.y);
            bMin.z = std::min(bMin.z, v.z);
            bMax.x = std::max(bMax.x, v.x);
            bMax.y = std::max(bMax.y, v.y);
            bMax.z = std::max(bMax.z, v.z);
        }

        filament::geometry::SurfaceOrientation *so = nullptr;
        if (hasUvs && triCount > 0) {
            std::vector<filament::math::uint3> tris(triCount);
            for (std::size_t t = 0; t < triCount; ++t) {
                tris[t] = {std::uint32_t(t * 3 + 0), std::uint32_t(t * 3 + 1),
                           std::uint32_t(t * 3 + 2)};
            }
            so = filament::geometry::SurfaceOrientation::Builder()
                     .vertexCount(vCount)
                     .normals(normals.data())
                     .uvs(uvs2.data())
                     .positions(positions.data())
                     .triangleCount(triCount)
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

        std::vector<PbrVertex> verts(vCount);
        for (std::size_t i = 0; i < vCount; ++i) {
            verts[i].px = src[i].x;
            verts[i].py = src[i].y;
            verts[i].pz = src[i].z;
            if (hasUvs) {
                verts[i].u = uvs2[i].x;
                verts[i].v = uvs2[i].y;
            } else {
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
        entry.meshWeak = meshPtr;
        entry.uvWeak = uvPtr;
        entry.vertexCount = vCount;
        entry.indexCount = std::uint32_t(vCount);
        entry.aabb.set({bMin.x, bMin.y, bMin.z}, {bMax.x, bMax.y, bMax.z});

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

        auto [ins, ok] = meshCache.emplace(key, std::move(entry));
        (void)ok;
        return &ins->second;
    }

    void updatePostAndColorGrading(const SceneLighting &lighting) {
        if (!engine || !view)
            return;

        const PostSettings &p = lighting.post;
        const bool colorChanged =
            !hasCachedColorPost ||
            std::abs(cachedColorPost.exposure - p.exposure) > 1e-4f ||
            cachedColorPost.toneMap != p.toneMap ||
            std::abs(cachedColorPost.saturation - p.saturation) > 1e-4f ||
            std::abs(cachedColorPost.contrast - p.contrast) > 1e-4f ||
            std::abs(cachedColorPost.vibrance - p.vibrance) > 1e-4f ||
            std::abs(cachedColorPost.temperature - p.temperature) > 1e-4f ||
            std::abs(cachedColorPost.tint - p.tint) > 1e-4f;

        if (colorChanged) {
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
            cachedColorPost = p;
            hasCachedColorPost = true;
        }

        const bool bloomChanged =
            !hasCachedFxPost || cachedFxPost.bloom != p.bloom ||
            std::abs(cachedFxPost.bloomIntensity - p.bloomIntensity) > 1e-4f ||
            std::abs(cachedFxPost.bloomThreshold - p.bloomThreshold) > 1e-4f;
        if (bloomChanged) {
            filament::View::BloomOptions bloomOpts{};
            bloomOpts.enabled = p.bloom;
            bloomOpts.strength = std::clamp(p.bloomIntensity, 0.0f, 1.0f);
            bloomOpts.threshold = (p.bloomThreshold > 0.0f);
            bloomOpts.highlight = 1000.0f;
            view->setBloomOptions(bloomOpts);
        }

        const bool aoChanged =
            !hasCachedFxPost || cachedFxPost.ambientOcclusion != p.ambientOcclusion ||
            std::abs(cachedFxPost.aoRadius - p.aoRadius) > 1e-4f ||
            std::abs(cachedFxPost.aoIntensity - p.aoIntensity) > 1e-4f;
        if (aoChanged) {
            filament::View::AmbientOcclusionOptions aoOpts{};
            aoOpts.enabled = p.ambientOcclusion;
            aoOpts.radius = p.aoRadius;
            aoOpts.intensity = p.aoIntensity;
            view->setAmbientOcclusionOptions(aoOpts);
        }

        const bool dofChanged =
            !hasCachedFxPost || cachedFxPost.dofEnabled != p.dofEnabled ||
            std::abs(cachedFxPost.dofBlurScale - p.dofBlurScale) > 1e-4f ||
            std::abs(cachedFxPost.dofFocusDistance - p.dofFocusDistance) > 1e-4f;
        if (dofChanged) {
            filament::View::DepthOfFieldOptions dofOpts{};
            dofOpts.enabled = p.dofEnabled;
            dofOpts.cocScale = p.dofBlurScale;
            if (camera && p.dofEnabled)
                camera->setFocusDistance(std::max(0.1f, p.dofFocusDistance));
            view->setDepthOfFieldOptions(dofOpts);
        }

        const bool vigChanged =
            !hasCachedFxPost || cachedFxPost.vignetteEnabled != p.vignetteEnabled ||
            std::abs(cachedFxPost.vignetteStrength - p.vignetteStrength) > 1e-4f;
        if (vigChanged) {
            const float vigStr = std::clamp(p.vignetteStrength, 0.0f, 1.0f);
            filament::View::VignetteOptions vigOpts{};
            vigOpts.enabled = p.vignetteEnabled && vigStr > 1e-4f;
            vigOpts.midPoint = 0.82f - 0.35f * vigStr;
            vigOpts.roundness = 0.5f;
            vigOpts.feather = 0.5f;
            vigOpts.color = {0.0f, 0.0f, 0.0f, vigStr};
            view->setVignetteOptions(vigOpts);
        }

        if (!hasCachedFxPost || cachedFxPost.ssrEnabled != p.ssrEnabled) {
            filament::View::ScreenSpaceReflectionsOptions ssrOpts{};
            ssrOpts.enabled = p.ssrEnabled;
            view->setScreenSpaceReflectionsOptions(ssrOpts);
        }

        cachedFxPost = p;
        hasCachedFxPost = true;

        const FogSnapshot curFog{lighting.heightFogDensity, lighting.heightFogBase,
                                 lighting.heightFogFalloff, lighting.heightFogColor};
        if (!hasCachedFog || !(cachedFog == curFog)) {
            filament::View::FogOptions fogOpts{};
            fogOpts.enabled = lighting.heightFogDensity > 1e-4f;
            fogOpts.density = lighting.heightFogDensity;
            fogOpts.height = lighting.heightFogBase;
            fogOpts.heightFalloff = lighting.heightFogFalloff;
            fogOpts.color = toFil(lighting.heightFogColor);
            fogOpts.inScatteringStart = 8.0f;
            fogOpts.inScatteringSize = 32.0f;
            view->setFogOptions(fogOpts);
            cachedFog = curFog;
            hasCachedFog = true;
        }

        const AaSnapshot targetAa =
            hasAaOverride ? aaOverride : AaSnapshot{!p.taaEnabled, false, 4, p.taaEnabled};
        if (!hasCachedAa || !(cachedAa == targetAa)) {
            view->setAntiAliasing(targetAa.fxaa ? filament::View::AntiAliasing::FXAA
                                                : filament::View::AntiAliasing::NONE);
            filament::View::MultiSampleAntiAliasingOptions msaaOpts{};
            msaaOpts.enabled = targetAa.msaa;
            msaaOpts.sampleCount = std::uint8_t(std::clamp(targetAa.msaaSamples, 1, 8));
            view->setMultiSampleAntiAliasingOptions(msaaOpts);

            filament::View::TemporalAntiAliasingOptions taaOpts{};
            taaOpts.enabled = targetAa.taa;
            view->setTemporalAntiAliasingOptions(taaOpts);

            cachedAa = targetAa;
            hasCachedAa = true;
        }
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
        const SunSnapshot curSun{
            dir,
            lighting.sunColor,
            lighting.sunIntensity,
            lighting.shadows,
            std::clamp(lighting.shadowResolution, 512u, 4096u),
            std::clamp(lighting.shadowCascades, 1, 4),
            lighting.shadowFar,
            studioLookDev};

        if (!hasCachedSun || !(cachedSun == curSun)) {
            filament::LightManager::ShadowOptions shOpts{};
            shOpts.mapSize = curSun.shadowResolution;
            shOpts.shadowCascades = std::uint8_t(curSun.shadowCascades);
            shOpts.shadowFar = curSun.shadowFar;
            shOpts.stable = true;

            filament::LightManager::Builder(filament::LightManager::Type::SUN)
                .color(toFil(curSun.sunColor))
                .intensity(std::max(0.0f, curSun.sunIntensity) *
                           (studioLookDev ? 90000.0f : 100000.0f))
                .direction({-dir.x, -dir.y, -dir.z})
                .castShadows(!studioLookDev && curSun.shadows)
                .shadowOptions(shOpts)
                .build(*engine, sunEnt);

            cachedSun = curSun;
            hasCachedSun = true;
            ++stats.rebuildCount;
        }

        if (!sunInScene) {
            scene->addEntity(sunEnt);
            sunInScene = true;
        }
    }

    const filament::Material *selectMaterialProto(const MaterialAsset *mat,
                                                  ViewportShadingMode shading,
                                                  bool hasWireIb, bool &outIsWire) const {
        outIsWire = (shading == ViewportShadingMode::Wireframe && matWire && hasWireIb);
        if (outIsWire)
            return matWire;
        if (shading == ViewportShadingMode::Solid || shading == ViewportShadingMode::Wireframe)
            return matSolid ? matSolid : matPbr;
        if (mat && mat->shadingModel == ShadingModel::StylizedToon && matToon)
            return matToon;
        if (mat && mat->alphaMode == AlphaMode::Mask && matPbrMask)
            return matPbrMask;
        if (mat && mat->alphaMode == AlphaMode::Blend && matPbrFade)
            return matPbrFade;
        return matPbr;
    }

    MeshMaterialSnapshot buildMaterialSnapshot(const MaterialAsset *mat, const Vec3 &tint,
                                               float entityEmission, bool entityDoubleSided,
                                               ViewportShadingMode shading,
                                               const filament::Material *proto, bool isWire,
                                               const SceneLighting &lighting) {
        MeshMaterialSnapshot s;
        s.shading = shading;
        s.proto = proto;
        s.baseColor = mat ? (mat->baseColor * tint) : tint;
        s.opacity = mat ? mat->opacity : 1.0f;
        s.doubleSided = isWire || entityDoubleSided || (mat && mat->doubleSided);

        if (proto == matWire) {
            s.baseColor = {0.55f + s.baseColor.x * 0.45f, 0.60f + s.baseColor.y * 0.40f,
                           0.66f + s.baseColor.z * 0.34f};
            s.opacity = 1.0f;
        } else if (proto == matSolid) {
            s.baseColor = {0.72f, 0.73f, 0.76f};
            s.opacity = 1.0f;
        } else if (proto == matToon) {
            const bool hasAlb =
                mat && (mat->customAlbedo || mat->texture != ProceduralTexture::None);
            s.hasAlbedoMap = hasAlb;
            s.albedoTex = (mat && mat->customAlbedo) ? getTexture(mat->customAlbedo)
                          : (mat && mat->texture != ProceduralTexture::None)
                              ? getProceduralTexture(mat->texture)
                              : ensureWhiteTex();
            s.shadowTint = mat ? mat->shadowTint : Vec3{0.35f, 0.30f, 0.45f};
            s.sunDir = unit(lighting.sunDirection, {-0.5f, 0.8f, 0.3f});
            s.sunColor = lighting.sunColor * std::max(0.2f, lighting.sunIntensity);
            s.toonSteps = mat ? float(mat->toonSteps) : 3.0f;
            s.toonSmoothness = mat ? mat->toonSmoothness : 0.08f;
            s.rimColor = mat ? mat->rimColor : Vec3{1, 1, 1};
            s.rimStrength = mat ? mat->rimStrength : 0.0f;
            s.rimPower = mat ? mat->rimPower : 3.0f;
            s.clearCoat = mat ? mat->clearCoat : 0.0f;
            s.uvScale = mat ? mat->uvScale : 1.0f;
        } else {
            const bool hasAlb =
                mat && (mat->customAlbedo || mat->texture != ProceduralTexture::None);
            s.hasAlbedoMap = hasAlb;
            s.albedoTex = (mat && mat->customAlbedo) ? getTexture(mat->customAlbedo)
                          : (mat && mat->texture != ProceduralTexture::None)
                              ? getProceduralTexture(mat->texture)
                              : ensureWhiteTex();
            s.hasNormalMap = (mat && mat->customNormal);
            s.normalTex = s.hasNormalMap ? getTexture(mat->customNormal) : ensureWhiteTex();
            s.hasMrMap = (mat && mat->customRoughness);
            s.mrTex = s.hasMrMap ? getTexture(mat->customRoughness) : ensureWhiteTex();
            s.hasAoMap = (mat && mat->customAo);
            s.aoTex = s.hasAoMap ? getTexture(mat->customAo) : ensureWhiteTex();
            s.hasEmissiveMap = (mat && mat->customEmissive);
            s.emissiveTex = s.hasEmissiveMap ? getTexture(mat->customEmissive) : ensureWhiteTex();

            s.metallic = mat ? mat->metallic : 0.0f;
            s.roughness = mat ? mat->roughness : 0.8f;
            s.reflectance = mat ? mat->reflectance : 0.5f;
            s.clearCoat = mat ? mat->clearCoat : 0.0f;
            s.clearCoatRoughness = mat ? mat->clearCoatRoughness : 0.1f;
            s.emissiveStrength = mat ? std::max(mat->emission, entityEmission) : entityEmission;
            if (s.hasEmissiveMap && s.emissiveStrength <= 1e-4f)
                s.emissiveStrength = 1.0f;
            s.emissiveColor = mat ? mat->emissiveColor : Vec3{1, 1, 1};
            s.normalScale = mat ? mat->normalStrength : 1.0f;
            s.aoStrength = mat ? mat->aoStrength : 1.0f;
            s.uvScale = mat ? mat->uvScale : 1.0f;
            s.mrPacked = (mat && mat->metallicRoughnessPacked);
        }
        return s;
    }

    void applyMaterialSnapshot(filament::MaterialInstance *mi, const MeshMaterialSnapshot &s) {
        if (!mi)
            return;
        filament::TextureSampler linearRepeat(
            filament::TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR,
            filament::TextureSampler::MagFilter::LINEAR,
            filament::TextureSampler::WrapMode::REPEAT);

        mi->setCullingMode(s.doubleSided ? filament::backend::CullingMode::NONE
                                         : filament::backend::CullingMode::BACK);

        if (s.proto == matWire || s.proto == matSolid) {
            mi->setParameter("baseColor", filament::math::float4{s.baseColor.x, s.baseColor.y,
                                                                 s.baseColor.z, s.opacity});
        } else if (s.proto == matToon) {
            mi->setParameter("baseColor", filament::math::float4{s.baseColor.x, s.baseColor.y,
                                                                 s.baseColor.z, s.opacity});
            mi->setParameter("shadowTint", toFil(s.shadowTint));
            mi->setParameter("sunDir", toFil(s.sunDir));
            mi->setParameter("sunColor", toFil(s.sunColor));
            mi->setParameter("toonSteps", s.toonSteps);
            mi->setParameter("toonSmoothness", s.toonSmoothness);
            mi->setParameter("rimColor", toFil(s.rimColor));
            mi->setParameter("rimStrength", s.rimStrength);
            mi->setParameter("rimPower", s.rimPower);
            mi->setParameter("clearCoat", s.clearCoat);
            mi->setParameter("uvScale", s.uvScale);
            mi->setParameter("hasAlbedoMap", s.hasAlbedoMap ? 1.0f : 0.0f);
            mi->setParameter("albedoMap", s.albedoTex, linearRepeat);
        } else {
            mi->setParameter("baseColor", filament::math::float4{s.baseColor.x, s.baseColor.y,
                                                                 s.baseColor.z, s.opacity});
            mi->setParameter("metallic", s.metallic);
            mi->setParameter("roughness", s.roughness);
            mi->setParameter("reflectance", s.reflectance);
            mi->setParameter("clearCoat", s.clearCoat);
            mi->setParameter("clearCoatRoughness", s.clearCoatRoughness);
            mi->setParameter("emissive",
                             filament::math::float4{s.emissiveColor.x, s.emissiveColor.y,
                                                    s.emissiveColor.z, s.emissiveStrength});
            mi->setParameter("normalScale", s.normalScale);
            mi->setParameter("aoStrength", s.aoStrength);
            mi->setParameter("uvScale", s.uvScale);
            mi->setParameter("hasAlbedoMap", s.hasAlbedoMap ? 1.0f : 0.0f);
            mi->setParameter("hasNormalMap", s.hasNormalMap ? 1.0f : 0.0f);
            mi->setParameter("hasMrMap", s.hasMrMap ? 1.0f : 0.0f);
            mi->setParameter("hasAoMap", s.hasAoMap ? 1.0f : 0.0f);
            mi->setParameter("hasEmissiveMap", s.hasEmissiveMap ? 1.0f : 0.0f);
            mi->setParameter("mrPacked", s.mrPacked ? 1.0f : 0.0f);
            mi->setParameter("albedoMap", s.albedoTex, linearRepeat);
            mi->setParameter("normalMap", s.normalTex, linearRepeat);
            mi->setParameter("mrMap", s.mrTex, linearRepeat);
            mi->setParameter("aoMap", s.aoTex, linearRepeat);
            mi->setParameter("emissiveMap", s.emissiveTex, linearRepeat);
        }
    }

    void destroyMeshSubEntity(SyncedEntity &se) {
        if (se.meshInScene && scene && !se.meshEntity.isNull()) {
            scene->remove(se.meshEntity);
            se.meshInScene = false;
        }
        if (!se.meshEntity.isNull()) {
            unregisterPickEntity(se.meshEntity);
            engine->destroy(se.meshEntity);
            utils::EntityManager::get().destroy(se.meshEntity);
            se.meshEntity = {};
        }
        if (se.matInst) {
            engine->destroy(se.matInst);
            se.matInst = nullptr;
        }
        se.matProto = nullptr;
        se.hasBuiltMesh = false;
        se.hasMatSnap = false;
        se.hasLastMeshMat4 = false;
        se.boundVb = nullptr;
        se.boundIb = nullptr;
    }

    void destroyLightSubEntity(SyncedEntity &se) {
        if (se.lightInScene && scene && !se.lightEntity.isNull()) {
            scene->remove(se.lightEntity);
            se.lightInScene = false;
        }
        if (!se.lightEntity.isNull()) {
            engine->destroy(se.lightEntity);
            utils::EntityManager::get().destroy(se.lightEntity);
            se.lightEntity = {};
        }
        se.hasBuiltLight = false;
        se.hasLastLightMat4 = false;
    }

    void syncEntities(const Scene &sosScene, ViewportShadingMode shading) {
        SOS_PROFILE_SCOPE_N("Filament::syncEntities");
        if (!engine || !scene)
            return;

        std::unordered_set<std::uint64_t> seen;
        auto &tm = engine->getTransformManager();
        auto &rm = engine->getRenderableManager();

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
            const WorldTransform wt = sosScene.worldTransform(e, sosScene.interpolateTransforms);

            if (hasVisibleMesh) {
                GpuMeshEntry *gpu = getOrBuildMesh(mc->asset, mc->uvs);
                if (gpu) {
                    if (se.meshEntity.isNull()) {
                        se.meshEntity = utils::EntityManager::get().create();
                        registerPickEntity(se.meshEntity, uuid);
                    }

                    const MaterialAsset *mat = mc->material.get();
                    bool isWire = false;
                    const filament::Material *proto =
                        selectMaterialProto(mat, shading, gpu->wireIb != nullptr, isWire);

                    filament::MaterialInstance *oldMatInst = nullptr;
                    bool matInstRecreated = false;
                    if (se.matProto != proto || !se.matInst) {
                        oldMatInst = se.matInst;
                        se.matInst = proto ? proto->createInstance() : nullptr;
                        se.matProto = proto;
                        se.hasMatSnap = false;
                        matInstRecreated = true;
                    }

                    if (se.matInst) {
                        MeshMaterialSnapshot newSnap =
                            buildMaterialSnapshot(mat, mc->tint, mc->emission, mc->doubleSided,
                                                  shading, proto, isWire, sosScene.lighting);
                        if (!se.hasMatSnap || !(se.matSnap == newSnap)) {
                            applyMaterialSnapshot(se.matInst, newSnap);
                            se.matSnap = newSnap;
                            se.hasMatSnap = true;
                        }

                        filament::IndexBuffer *activeIb = isWire ? gpu->wireIb : gpu->ib;
                        const std::uint32_t activeIdxCount =
                            isWire ? gpu->wireIndexCount : gpu->indexCount;
                        const bool castsShadow = !isWire && mc->castsShadow;

                        const bool needsBuild = !se.hasBuiltMesh || se.boundVb != gpu->vb ||
                                                se.boundIb != activeIb || se.boundWire != isWire;

                        if (needsBuild) {
                            filament::RenderableManager::Builder(1)
                                .boundingBox(gpu->aabb)
                                .material(0, se.matInst)
                                .geometry(
                                    0,
                                    isWire ? filament::RenderableManager::PrimitiveType::LINES
                                           : filament::RenderableManager::PrimitiveType::TRIANGLES,
                                    gpu->vb, activeIb, 0, activeIdxCount)
                                .culling(true)
                                .castShadows(castsShadow)
                                .receiveShadows(!isWire)
                                .build(*engine, se.meshEntity);
                            se.hasBuiltMesh = true;
                            se.boundVb = gpu->vb;
                            se.boundIb = activeIb;
                            se.boundWire = isWire;
                            se.boundCastsShadow = castsShadow;
                            ++stats.rebuildCount;
                        } else {
                            if (matInstRecreated) {
                                if (auto ri = rm.getInstance(se.meshEntity); ri.isValid())
                                    rm.setMaterialInstanceAt(ri, 0, se.matInst);
                            }
                            if (se.boundCastsShadow != castsShadow) {
                                if (auto ri = rm.getInstance(se.meshEntity); ri.isValid())
                                    rm.setCastShadows(ri, castsShadow);
                                se.boundCastsShadow = castsShadow;
                            }
                            ++stats.cachedRenderables;
                        }

                        if (!se.hasLastMeshMat4 || !worldTransformEqual(se.lastMeshWt, wt)) {
                            const filament::math::mat4f modelMat = toFilMat4(wt);
                            auto ti = tm.getInstance(se.meshEntity);
                            if (!ti)
                                tm.create(se.meshEntity, {}, modelMat);
                            else
                                tm.setTransform(ti, modelMat);
                            se.lastMeshWt = wt;
                            se.hasLastMeshMat4 = true;
                        }

                        if (!se.meshInScene) {
                            scene->addEntity(se.meshEntity);
                            se.meshInScene = true;
                        }

                        ++stats.drawCalls;
                        stats.triangles += gpu->indexCount / 3u;
                    }
                    if (oldMatInst)
                        engine->destroy(oldMatInst);
                }
            } else if (!se.meshEntity.isNull()) {
                destroyMeshSubEntity(se);
            }

            if (pl) {
                if (se.lightEntity.isNull())
                    se.lightEntity = utils::EntityManager::get().create();

                LightSnapshot curLight{pl->isSpot(),
                                       pl->color,
                                       pl->intensity,
                                       pl->range,
                                       unit(pl->direction, {0, -1, 0}),
                                       pl->innerConeCos,
                                       pl->outerConeCos,
                                       pl->castsShadow};

                if (!se.hasBuiltLight || !(se.lightSnap == curLight)) {
                    auto ltype = curLight.isSpot ? filament::LightManager::Type::FOCUSED_SPOT
                                                 : filament::LightManager::Type::POINT;
                    auto lb = filament::LightManager::Builder(ltype)
                                  .color(toFil(curLight.color))
                                  .intensity(std::max(0.0f, curLight.intensity) * 2500.0f)
                                  .falloff(std::max(0.1f, curLight.range))
                                  .castShadows(curLight.castsShadow);
                    if (curLight.isSpot) {
                        float innerRad = std::acos(std::clamp(curLight.innerConeCos, -1.0f, 1.0f));
                        float outerRad = std::acos(std::clamp(curLight.outerConeCos, -1.0f, 1.0f));
                        lb.spotLightCone(innerRad, std::max(innerRad + 0.02f, outerRad));
                        lb.direction(toFil(curLight.direction));
                    }
                    lb.build(*engine, se.lightEntity);
                    se.lightSnap = curLight;
                    se.hasBuiltLight = true;
                    ++stats.rebuildCount;
                }

                if (!se.hasLastLightMat4 || !worldTransformEqual(se.lastLightWt, wt)) {
                    const filament::math::mat4f modelMat = toFilMat4(wt);
                    auto ti = tm.getInstance(se.lightEntity);
                    if (!ti)
                        tm.create(se.lightEntity, {}, modelMat);
                    else
                        tm.setTransform(ti, modelMat);
                    se.lastLightWt = wt;
                    se.hasLastLightMat4 = true;
                }

                if (!se.lightInScene) {
                    scene->addEntity(se.lightEntity);
                    se.lightInScene = true;
                }
            } else if (!se.lightEntity.isNull()) {
                destroyLightSubEntity(se);
            }
        }

        for (auto it = entities.begin(); it != entities.end();) {
            if (!seen.count(it->first)) {
                destroyMeshSubEntity(it->second);
                destroyLightSubEntity(it->second);
                it = entities.erase(it);
            } else {
                ++it;
            }
        }
    }

    void destroyInstancedBatches(SyncedInstancedEntity &sie) {
        if (!engine)
            return;
        for (auto &b : sie.batches) {
            if (b.inScene && scene && !b.entity.isNull()) {
                scene->remove(b.entity);
                b.inScene = false;
            }
            if (!b.entity.isNull()) {
                unregisterPickEntity(b.entity);
                engine->destroy(b.entity);
                utils::EntityManager::get().destroy(b.entity);
                b.entity = {};
            }
            if (b.instanceBuffer) {
                engine->destroy(b.instanceBuffer);
                b.instanceBuffer = nullptr;
            }
        }
        sie.batches.clear();
    }

    void syncInstancedMeshes(const Scene &sosScene, ViewportShadingMode shading) {
        SOS_PROFILE_SCOPE_N("Filament::syncInstanced");
        if (!engine || !scene)
            return;

        const std::size_t maxPerBatch = std::max<std::size_t>(1, engine->getMaxAutomaticInstances());
        std::unordered_set<std::uint64_t> seen;
        auto &tm = engine->getTransformManager();
        auto &rm = engine->getRenderableManager();

        for (const auto &e : sosScene.entities()) {
            if (!e.active())
                continue;
            const auto *imc = e.tryGet<InstancedMeshComponent>();
            if (!imc || !imc->visible || !imc->asset || imc->asset->empty() ||
                imc->instances.empty())
                continue;

            GpuMeshEntry *gpu = getOrBuildMesh(imc->asset, imc->uvs);
            if (!gpu)
                continue;

            const std::uint64_t uuid = e.id();
            seen.insert(uuid);
            auto &sie = instancedEntities[uuid];

            const MaterialAsset *mat = imc->material.get();
            bool isWire = false;
            const filament::Material *proto =
                selectMaterialProto(mat, shading, gpu->wireIb != nullptr, isWire);

            filament::MaterialInstance *oldMatInst = nullptr;
            bool matInstRecreated = false;
            if (sie.matProto != proto || !sie.matInst) {
                oldMatInst = sie.matInst;
                sie.matInst = proto ? proto->createInstance() : nullptr;
                sie.matProto = proto;
                sie.hasMatSnap = false;
                matInstRecreated = true;
            }
            if (!sie.matInst) {
                if (oldMatInst)
                    engine->destroy(oldMatInst);
                continue;
            }

            MeshMaterialSnapshot newSnap =
                buildMaterialSnapshot(mat, {1.f, 1.f, 1.f}, 0.f, imc->doubleSided, shading, proto,
                                      isWire, sosScene.lighting);
            if (!sie.hasMatSnap || !(sie.matSnap == newSnap)) {
                applyMaterialSnapshot(sie.matInst, newSnap);
                sie.matSnap = newSnap;
                sie.hasMatSnap = true;
            }

            filament::IndexBuffer *activeIb = isWire ? gpu->wireIb : gpu->ib;
            const std::uint32_t activeIdxCount = isWire ? gpu->wireIndexCount : gpu->indexCount;
            const bool castsShadow = !isWire && imc->castsShadow;
            const std::size_t total = imc->instances.size();
            const std::size_t batchCount = (total + maxPerBatch - 1) / maxPerBatch;

            const bool needsRebuild =
                imc->dirty || sie.batches.size() != batchCount || sie.boundVb != gpu->vb ||
                sie.boundIb != activeIb || sie.boundWire != isWire ||
                sie.boundTotalInstances != total;

            const WorldTransform wt = sosScene.worldTransform(e, sosScene.interpolateTransforms);
            const filament::math::mat4f modelMat = toFilMat4(wt);

            if (needsRebuild) {
                destroyInstancedBatches(sie);
                sie.batches.resize(batchCount);
                for (std::size_t bi = 0; bi < batchCount; ++bi) {
                    const std::size_t start = bi * maxPerBatch;
                    const std::size_t count = std::min(maxPerBatch, total - start);
                    std::vector<filament::math::mat4f> localMats(count);
                    filament::Box combinedAabb{};
                    for (std::size_t k = 0; k < count; ++k) {
                        localMats[k] = instanceLocalToFilMat4(imc->instances[start + k]);
                        const filament::Box instBox =
                            filament::Box::transform(localMats[k].upperLeft(),
                                                     localMats[k][3].xyz, gpu->aabb);
                        if (k == 0)
                            combinedAabb = instBox;
                        else
                            combinedAabb.unionSelf(instBox);
                    }

                    auto &b = sie.batches[bi];
                    b.capacity = count;
                    b.count = count;
                    b.instanceBuffer = filament::InstanceBuffer::Builder(count)
                                           .localTransforms(localMats.data())
                                           .build(*engine);
                    b.entity = utils::EntityManager::get().create();
                    registerPickEntity(b.entity, uuid);

                    filament::RenderableManager::Builder(1)
                        .boundingBox(combinedAabb)
                        .material(0, sie.matInst)
                        .geometry(0,
                                  isWire ? filament::RenderableManager::PrimitiveType::LINES
                                         : filament::RenderableManager::PrimitiveType::TRIANGLES,
                                  gpu->vb, activeIb, 0, activeIdxCount)
                        .culling(true)
                        .castShadows(castsShadow)
                        .receiveShadows(!isWire)
                        .instances(count, b.instanceBuffer)
                        .build(*engine, b.entity);
                    ++stats.rebuildCount;
                }
                sie.boundVb = gpu->vb;
                sie.boundIb = activeIb;
                sie.boundWire = isWire;
                sie.boundCastsShadow = castsShadow;
                sie.boundTotalInstances = total;
                sie.boundTriCountPerInstance = gpu->indexCount / 3u;
                const_cast<InstancedMeshComponent *>(imc)->dirty = false;
            } else {
                for (auto &b : sie.batches) {
                    if (matInstRecreated) {
                        if (auto ri = rm.getInstance(b.entity); ri.isValid())
                            rm.setMaterialInstanceAt(ri, 0, sie.matInst);
                    }
                    if (sie.boundCastsShadow != castsShadow) {
                        if (auto ri = rm.getInstance(b.entity); ri.isValid())
                            rm.setCastShadows(ri, castsShadow);
                    }
                    ++stats.cachedRenderables;
                }
                sie.boundCastsShadow = castsShadow;
            }
            if (oldMatInst)
                engine->destroy(oldMatInst);

            for (auto &b : sie.batches) {
                auto ti = tm.getInstance(b.entity);
                if (!ti)
                    tm.create(b.entity, {}, modelMat);
                else
                    tm.setTransform(ti, modelMat);
                if (!b.inScene) {
                    scene->addEntity(b.entity);
                    b.inScene = true;
                }
                ++stats.drawCalls;
                stats.triangles += sie.boundTriCountPerInstance * std::uint32_t(b.count);
            }
            stats.activeInstances += std::uint32_t(total);
        }

        for (auto it = instancedEntities.begin(); it != instancedEntities.end();) {
            if (!seen.count(it->first)) {
                destroyInstancedBatches(it->second);
                if (it->second.matInst) {
                    engine->destroy(it->second.matInst);
                    it->second.matInst = nullptr;
                }
                it = instancedEntities.erase(it);
            } else {
                ++it;
            }
        }
    }

    void destroyDynamicVfxBatch(DynamicVfxBatch &b) {
        if (!engine)
            return;
        if (b.inScene && scene && !b.entity.isNull()) {
            scene->remove(b.entity);
            b.inScene = false;
        }
        if (!b.entity.isNull()) {
            engine->destroy(b.entity);
            utils::EntityManager::get().destroy(b.entity);
            b.entity = {};
        }
        if (b.vb) {
            engine->destroy(b.vb);
            b.vb = nullptr;
        }
        if (b.ib) {
            engine->destroy(b.ib);
            b.ib = nullptr;
        }
        if (b.matInst) {
            engine->destroy(b.matInst);
            b.matInst = nullptr;
        }
        b.capVerts = 0;
        b.capIndices = 0;
    }

    void uploadDynamicVfxBatch(DynamicVfxBatch &b, const std::vector<VfxVertex> &verts,
                               const std::vector<std::uint32_t> &indices,
                               std::uint16_t blendOrder) {
        if (!engine || !scene || !matDebug)
            return;
        if (verts.empty() || indices.empty()) {
            if (b.inScene && !b.entity.isNull()) {
                scene->remove(b.entity);
                b.inScene = false;
            }
            return;
        }

        if (!b.matInst)
            b.matInst = matDebug->createInstance();
        if (!b.matInst)
            return;

        if (verts.size() > b.capVerts) {
            if (b.inScene && !b.entity.isNull()) {
                scene->remove(b.entity);
                b.inScene = false;
            }
            if (b.vb)
                engine->destroy(b.vb);
            b.capVerts = std::max(verts.size(), std::size_t(512));
            b.vb = filament::VertexBuffer::Builder()
                       .vertexCount(std::uint32_t(b.capVerts))
                       .bufferCount(1)
                       .attribute(filament::VertexAttribute::POSITION, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT3, 0,
                                  sizeof(VfxVertex))
                       .attribute(filament::VertexAttribute::COLOR, 0,
                                  filament::VertexBuffer::AttributeType::FLOAT4, 12,
                                  sizeof(VfxVertex))
                       .build(*engine);
        }
        if (indices.size() > b.capIndices) {
            if (b.inScene && !b.entity.isNull()) {
                scene->remove(b.entity);
                b.inScene = false;
            }
            if (b.ib)
                engine->destroy(b.ib);
            b.capIndices = std::max(indices.size(), std::size_t(1024));
            b.ib = filament::IndexBuffer::Builder()
                       .indexCount(std::uint32_t(b.capIndices))
                       .bufferType(filament::IndexBuffer::IndexType::UINT)
                       .build(*engine);
        }

        if (b.entity.isNull())
            b.entity = utils::EntityManager::get().create();

        const std::size_t vbBytes = verts.size() * sizeof(VfxVertex);
        auto *vCopy = new VfxVertex[verts.size()];
        std::memcpy(vCopy, verts.data(), vbBytes);
        b.vb->setBufferAt(
            *engine, 0,
            filament::VertexBuffer::BufferDescriptor(
                vCopy, vbBytes,
                [](void *p, std::size_t, void *) { delete[] static_cast<VfxVertex *>(p); }));

        const std::size_t ibBytes = indices.size() * sizeof(std::uint32_t);
        auto *iCopy = new std::uint32_t[indices.size()];
        std::memcpy(iCopy, indices.data(), ibBytes);
        b.ib->setBuffer(
            *engine,
            filament::IndexBuffer::BufferDescriptor(
                iCopy, ibBytes,
                [](void *p, std::size_t, void *) { delete[] static_cast<std::uint32_t *>(p); }));

        filament::RenderableManager::Builder(1)
            .boundingBox({{0.f, 0.f, 0.f}, {10000.f, 10000.f, 10000.f}})
            .material(0, b.matInst)
            .geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, b.vb, b.ib, 0,
                      std::uint32_t(indices.size()))
            .culling(false)
            .castShadows(false)
            .receiveShadows(false)
            .priority(5)
            .blendOrder(0, blendOrder)
            .globalBlendOrderEnabled(0, true)
            .build(*engine, b.entity);

        if (!b.inScene) {
            scene->addEntity(b.entity);
            b.inScene = true;
        }
        ++stats.drawCalls;
        stats.triangles += std::uint32_t(indices.size() / 3u);
    }

    void syncParticles(const Scene &sosScene, const Camera &cam) {
        std::vector<VfxVertex> verts;
        std::vector<std::uint32_t> indices;

        const Vec3 camFwd = cam.forward();
        const Vec3 camRight = cam.right();
        const Vec3 camUp = cross(camRight, camFwd);

        for (const auto &e : sosScene.entities()) {
            if (!e.active())
                continue;
            const auto *pe = e.tryGet<ParticleEmitterComponent>();
            if (!pe || pe->live.empty())
                continue;

            stats.activeParticles += std::uint32_t(pe->live.size());
            const WorldTransform wt =
                pe->worldSpace ? WorldTransform{}
                               : sosScene.worldTransform(e, sosScene.interpolateTransforms);

            for (const Particle &pt : pe->live) {
                const float t = std::clamp(pt.age / std::max(0.001f, pt.lifetime), 0.f, 1.f);
                const float size =
                    std::max(0.002f, pe->sizeStart + (pe->sizeEnd - pe->sizeStart) * t) *
                    pt.sizeScale;
                const Vec3 col = mix(pe->colorStart, pe->colorEnd, t);
                const float alpha =
                    std::clamp(pe->opacityStart + (pe->opacityEnd - pe->opacityStart) * t, 0.f, 1.f);
                if (alpha <= 1e-3f)
                    continue;
                const float em =
                    std::max(0.f, pe->emissionStart + (pe->emissionEnd - pe->emissionStart) * t);
                const Vec3 hdrCol = col * em;
                const Vec3 pos = pe->worldSpace ? pt.position : wt.transformPoint(pt.position);

                Vec3 ax, ay;
                if (pe->stretchWithVelocity && length(pt.velocity) > 1e-4f) {
                    const Vec3 velDir = unit(pt.velocity);
                    const Vec3 toCam = unit(cam.position - pos, -camFwd);
                    const Vec3 side = unit(cross(toCam, velDir), camRight);
                    const float stretchLen = size * (1.f + length(pt.velocity) * pe->stretchFactor);
                    ax = side * size;
                    ay = velDir * stretchLen;
                } else {
                    const float cs = std::cos(pt.rotation);
                    const float sn = std::sin(pt.rotation);
                    ax = (camRight * cs + camUp * sn) * size;
                    ay = (-camRight * sn + camUp * cs) * size;
                }

                if (pe->sprite == ParticleSprite::Ring) {
                    constexpr int kSegs = 12;
                    const std::uint32_t base = std::uint32_t(verts.size());
                    for (int s = 0; s < kSegs; ++s) {
                        const float ang = float(s) * float(2.0 * pi) / float(kSegs);
                        const Vec3 dir = ax * std::cos(ang) + ay * std::sin(ang);
                        const Vec3 pIn = pos + dir * 0.55f;
                        const Vec3 pOut = pos + dir * 1.0f;
                        verts.push_back({pIn.x, pIn.y, pIn.z, hdrCol.x, hdrCol.y, hdrCol.z, alpha});
                        verts.push_back({pOut.x, pOut.y, pOut.z, hdrCol.x, hdrCol.y, hdrCol.z, 0.f});
                    }
                    for (int s = 0; s < kSegs; ++s) {
                        const std::uint32_t n = std::uint32_t((s + 1) % kSegs);
                        const std::uint32_t i0 = base + std::uint32_t(s) * 2u;
                        const std::uint32_t i1 = base + n * 2u;
                        indices.push_back(i0);
                        indices.push_back(i0 + 1);
                        indices.push_back(i1 + 1);
                        indices.push_back(i0);
                        indices.push_back(i1 + 1);
                        indices.push_back(i1);
                    }
                } else {
                    constexpr int kSegs = 8;
                    const std::uint32_t centerIdx = std::uint32_t(verts.size());
                    verts.push_back({pos.x, pos.y, pos.z, hdrCol.x, hdrCol.y, hdrCol.z, alpha});
                    for (int s = 0; s < kSegs; ++s) {
                        const float ang = float(s) * float(2.0 * pi) / float(kSegs);
                        const Vec3 p = pos + ax * std::cos(ang) + ay * std::sin(ang);
                        verts.push_back({p.x, p.y, p.z, hdrCol.x, hdrCol.y, hdrCol.z, 0.f});
                    }
                    for (int s = 0; s < kSegs; ++s) {
                        const std::uint32_t next = std::uint32_t((s + 1) % kSegs);
                        indices.push_back(centerIdx);
                        indices.push_back(centerIdx + 1u + std::uint32_t(s));
                        indices.push_back(centerIdx + 1u + next);
                    }
                }
            }
        }

        uploadDynamicVfxBatch(particleBatch, verts, indices, 60);
    }

    void syncTrails(const Scene &sosScene, const Camera &cam) {
        std::vector<VfxVertex> verts;
        std::vector<std::uint32_t> indices;

        const Vec3 camFwd = cam.forward();
        const Vec3 camRight = cam.right();

        for (const auto &e : sosScene.entities()) {
            if (!e.active())
                continue;
            const auto *tc = e.tryGet<TrailComponent>();
            if (!tc || tc->points.size() < 2)
                continue;

            ++stats.activeTrails;
            const std::size_t n = tc->points.size();
            const std::uint32_t base = std::uint32_t(verts.size());
            const float em = std::max(0.f, tc->emission);

            for (std::size_t i = 0; i < n; ++i) {
                const auto &pt = tc->points[i];
                const float t = tc->lifetime > 1e-4f
                                    ? std::clamp(pt.age / tc->lifetime, 0.f, 1.f)
                                    : float(i) / float(n - 1);
                const float halfW =
                    std::max(0.002f, tc->widthStart + (tc->widthEnd - tc->widthStart) * t) * 0.5f;
                const Vec3 col = mix(tc->colorStart, tc->colorEnd, t) * em;
                const float alpha =
                    std::clamp(tc->opacityStart + (tc->opacityEnd - tc->opacityStart) * t, 0.f, 1.f);

                const Vec3 prevPos = (i > 0) ? tc->points[i - 1].position : pt.position;
                const Vec3 nextPos = (i + 1 < n) ? tc->points[i + 1].position : pt.position;
                const Vec3 tangent = unit(prevPos - nextPos, {0.f, 1.f, 0.f});
                const Vec3 toCam = unit(cam.position - pt.position, -camFwd);
                const Vec3 side = unit(cross(toCam, tangent), camRight);

                const Vec3 pL = pt.position - side * halfW;
                const Vec3 pC = pt.position;
                const Vec3 pR = pt.position + side * halfW;

                verts.push_back({pL.x, pL.y, pL.z, col.x, col.y, col.z, alpha * 0.12f});
                verts.push_back({pC.x, pC.y, pC.z, col.x, col.y, col.z, alpha});
                verts.push_back({pR.x, pR.y, pR.z, col.x, col.y, col.z, alpha * 0.12f});
            }

            for (std::size_t i = 0; i + 1 < n; ++i) {
                const std::uint32_t r0 = base + std::uint32_t(i) * 3u;
                const std::uint32_t r1 = base + std::uint32_t(i + 1) * 3u;
                // Left half
                indices.push_back(r0 + 0); indices.push_back(r1 + 0); indices.push_back(r1 + 1);
                indices.push_back(r0 + 0); indices.push_back(r1 + 1); indices.push_back(r0 + 1);
                // Right half
                indices.push_back(r0 + 1); indices.push_back(r1 + 1); indices.push_back(r1 + 2);
                indices.push_back(r0 + 1); indices.push_back(r1 + 2); indices.push_back(r0 + 2);
            }
        }

        uploadDynamicVfxBatch(trailBatch, verts, indices, 55);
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
        pickState->alive.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(pickState->mtx);
            pickState->filIdToUuid.clear();
            pickState->gltfFilIdToUuid.clear();
        }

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

        destroyDynamicVfxBatch(particleBatch);
        destroyDynamicVfxBatch(trailBatch);

        for (auto &[id, sie] : instancedEntities) {
            destroyInstancedBatches(sie);
            if (sie.matInst)
                engine->destroy(sie.matInst);
        }
        instancedEntities.clear();

        for (auto &[id, se] : entities) {
            destroyMeshSubEntity(se);
            destroyLightSubEntity(se);
        }
        entities.clear();

        if (sunInScene && scene && !sunEnt.isNull())
            scene->remove(sunEnt);
        if (!sunEnt.isNull()) {
            engine->destroy(sunEnt);
            utils::EntityManager::get().destroy(sunEnt);
            sunEnt = {};
            sunInScene = false;
        }

        for (auto &[key, gm] : meshCache)
            destroyGpuMeshEntry(gm);
        meshCache.clear();

        for (auto &[key, ct] : texCache) {
            if (ct.tex)
                engine->destroy(ct.tex);
        }
        texCache.clear();
        for (auto &[k, tex] : procTexCache)
            engine->destroy(tex);
        procTexCache.clear();
        if (whiteTex) {
            engine->destroy(whiteTex);
            whiteTex = nullptr;
        }

        for (auto &[name, cm] : customMaterials) {
            if (cm)
                engine->destroy(cm);
        }
        customMaterials.clear();

        for (filament::Material *m : {matPbr, matPbrMask, matPbrFade, matToon, matSolid, matWire,
                                      matTerrain, matDebug, matDebugXray}) {
            if (m)
                engine->destroy(m);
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
        impl_->swapChain =
            eng->createSwapChain(cfg.nativeWindow, filament::SwapChain::CONFIG_READABLE);
        if (!impl_->swapChain)
            impl_->swapChain = eng->createSwapChain(cfg.nativeWindow);
    } else {
        impl_->swapChain = eng->createSwapChain(impl_->swapW, impl_->swapH,
                                                filament::SwapChain::CONFIG_READABLE);
        if (!impl_->swapChain)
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

void FilamentRenderer::setAntialiasing(bool fxaa, bool msaa, int msaaSamples, bool taa) {
    if (!impl_)
        return;
    impl_->hasAaOverride = true;
    impl_->aaOverride = {fxaa, msaa, std::clamp(msaaSamples, 1, 8), taa};
}

void FilamentRenderer::setRenderScale(float scale) {
    if (!valid())
        return;
    const float clamped = std::clamp(scale, 0.25f, 2.0f);
    if (std::abs(impl_->renderScale - clamped) <= 1e-4f)
        return;
    impl_->renderScale = clamped;
    filament::View::DynamicResolutionOptions dynOpts{};
    dynOpts.enabled = std::abs(clamped - 1.0f) > 1e-3f;
    dynOpts.minScale = {clamped, clamped};
    dynOpts.maxScale = {clamped, clamped};
    dynOpts.homogeneousScaling = true;
    dynOpts.quality = filament::View::QualityLevel::MEDIUM;
    impl_->view->setDynamicResolutionOptions(dynOpts);
}

bool FilamentRenderer::registerCustomMaterial(const std::string &name, const void *data,
                                              std::size_t size) {
    if (!valid() || name.empty() || !data || size == 0)
        return false;
    auto *mat = filament::Material::Builder().package(data, size).build(*impl_->engine);
    if (!mat)
        return false;
    if (auto it = impl_->customMaterials.find(name); it != impl_->customMaterials.end()) {
        if (it->second)
            impl_->engine->destroy(it->second);
        it->second = mat;
    } else {
        impl_->customMaterials.emplace(name, mat);
    }
    return true;
}

filament::Material *FilamentRenderer::findCustomMaterial(const std::string &name) const {
    if (!impl_)
        return nullptr;
    auto it = impl_->customMaterials.find(name);
    return (it != impl_->customMaterials.end()) ? it->second : nullptr;
}

void FilamentRenderer::resizeSwapChain(std::uint32_t width, std::uint32_t height) {
    impl_->swapW = std::max(1u, width);
    impl_->swapH = std::max(1u, height);
    if (impl_->engine && impl_->headlessOffscreen && impl_->swapChain) {
        impl_->engine->destroy(impl_->swapChain);
        impl_->swapChain = impl_->engine->createSwapChain(
            impl_->swapW, impl_->swapH, filament::SwapChain::CONFIG_READABLE);
        if (!impl_->swapChain)
            impl_->swapChain = impl_->engine->createSwapChain(impl_->swapW, impl_->swapH);
    }
}

bool FilamentRenderer::renderScene(
    const Scene &scene, const Camera &cam, const Projection &proj, const FrameSize &frame,
    float dt, ViewportShadingMode shading, const DebugDraw *dbg,
    const std::function<void(filament::View &, FilamentHudRenderer &)> &hudCb) {
    SOS_PROFILE_SCOPE_N("Filament::renderScene");
    if (!valid())
        return false;

    const std::uint32_t w = std::max(1u, frame.drawable.x);
    const std::uint32_t h = std::max(1u, frame.drawable.y);
    const bool studioLookDev = (shading == ViewportShadingMode::MaterialPreview);

    impl_->view->setRenderTarget(nullptr);
    impl_->view->setViewport({0, 0, w, h});
    impl_->overlayView->setViewport({0, 0, w, h});

    auto resolveLighting = [&](const Scene &sc) -> SceneLighting {
        SceneLighting eff = sc.lighting;
        for (const auto &e : sc.entities()) {
            if (!e.active())
                continue;
            if (const auto *sb = e.tryGet<SkyboxComponent>(); sb && !sb->hdriPath.empty()) {
                eff.hdriPath = sb->hdriPath;
                eff.iblIntensity = sb->intensity;
                eff.iblRotationDeg = sb->rotationDeg;
                break;
            }
        }
        return eff;
    };

    const SceneLighting effLighting = resolveLighting(scene);
    impl_->stats = {};
    const bool isWireframe = (shading == ViewportShadingMode::Wireframe);
    impl_->syncCamera(cam, proj, w, h);
    impl_->ibl->sync(impl_->scene, effLighting, studioLookDev);
    impl_->syncSun(effLighting, studioLookDev);
    impl_->updatePostAndColorGrading(effLighting);
    impl_->syncEntities(scene, shading);
    impl_->syncInstancedMeshes(scene, shading);
    {
        SOS_PROFILE_SCOPE_N("Filament::syncEffects");
        impl_->syncParticles(scene, cam);
        impl_->syncTrails(scene, cam);
    }
    impl_->gltf->syncAndAnimate(scene, dt);
    {
        std::lock_guard<std::mutex> lock(impl_->pickState->mtx);
        impl_->pickState->gltfFilIdToUuid = impl_->gltf->renderableToUuidMap();
    }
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
    impl_->pruneCaches();
    impl_->terrain->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    impl_->gltf->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    if (dbg)
        impl_->debug->uploadAndSync(*dbg);
    else if (impl_->debug)
        impl_->debug->clearLines();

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
    SOS_PROFILE_SCOPE_N("Filament::renderSceneToTexture");
    if (!valid())
        return nullptr;
    width = std::max(1u, width);
    height = std::max(1u, height);
    const bool studioLookDev = (shading == ViewportShadingMode::MaterialPreview);

    impl_->ensureRenderTarget(width, height);
    impl_->view->setRenderTarget(impl_->renderTarget);
    impl_->view->setViewport({0, 0, width, height});

    SceneLighting effLighting = scene.lighting;
    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        if (const auto *sb = e.tryGet<SkyboxComponent>(); sb && !sb->hdriPath.empty()) {
            effLighting.hdriPath = sb->hdriPath;
            effLighting.iblIntensity = sb->intensity;
            effLighting.iblRotationDeg = sb->rotationDeg;
            break;
        }
    }

    impl_->stats = {};
    const bool isWireframe = (shading == ViewportShadingMode::Wireframe);
    impl_->syncCamera(cam, proj, width, height);
    impl_->ibl->sync(impl_->scene, effLighting, studioLookDev);
    impl_->syncSun(effLighting, studioLookDev);
    impl_->updatePostAndColorGrading(effLighting);
    impl_->syncEntities(scene, shading);
    impl_->syncInstancedMeshes(scene, shading);
    {
        SOS_PROFILE_SCOPE_N("Filament::syncEffects");
        impl_->syncParticles(scene, cam);
        impl_->syncTrails(scene, cam);
    }
    impl_->gltf->syncAndAnimate(scene, dt);
    {
        std::lock_guard<std::mutex> lock(impl_->pickState->mtx);
        impl_->pickState->gltfFilIdToUuid = impl_->gltf->renderableToUuidMap();
    }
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
    impl_->pruneCaches();
    impl_->terrain->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    impl_->gltf->accumulateStats(impl_->stats.drawCalls, impl_->stats.triangles);
    if (dbg)
        impl_->debug->uploadAndSync(*dbg);
    else if (impl_->debug)
        impl_->debug->clearLines();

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
    std::shared_ptr<PickState> ps = impl_->pickState;
    impl_->view->pick(x, y, [ps](filament::View::PickingQueryResult const &res) {
        if (!ps->alive.load(std::memory_order_acquire))
            return;
        std::uint64_t uuid = 0;
        {
            std::lock_guard<std::mutex> lock(ps->mtx);
            const std::uint32_t id = res.renderable.getId();
            if (auto it = ps->filIdToUuid.find(id); it != ps->filIdToUuid.end())
                uuid = it->second;
            else if (auto git = ps->gltfFilIdToUuid.find(id); git != ps->gltfFilIdToUuid.end())
                uuid = git->second;
        }
        ps->lastPickedUuid.store(uuid, std::memory_order_release);
    });
    return ps->lastPickedUuid.load(std::memory_order_acquire);
}

std::vector<std::string> FilamentRenderer::gltfAnimationNames(const std::string &path) const {
    return impl_ && impl_->gltf ? impl_->gltf->animationNames(path) : std::vector<std::string>{};
}

std::optional<WorldTransform> FilamentRenderer::gltfBoneWorldTransform(
    std::uint64_t entityUuid, const std::string &boneName) const {
    return impl_ && impl_->gltf ? impl_->gltf->getBoneWorldTransform(entityUuid, boneName)
                                : std::nullopt;
}

std::vector<std::string> FilamentRenderer::gltfBoneNames(std::uint64_t entityUuid) const {
    return impl_ && impl_->gltf ? impl_->gltf->boneNames(entityUuid) : std::vector<std::string>{};
}

RenderStats FilamentRenderer::lastStats() const {
    return impl_ ? impl_->stats : RenderStats{};
}

} // namespace sos
