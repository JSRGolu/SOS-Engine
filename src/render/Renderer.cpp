#include "render/Renderer.hpp"
#include "LightingShaders.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <tuple>
namespace sos {
namespace {
constexpr double texturePeriod = 64.0;
constexpr std::size_t boneUboBytes = Skeleton::maxBones * 16 * sizeof(float);

Vec3 wrapOrigin(Vec3 p) {
    return {p.x - std::floor(p.x / texturePeriod) * texturePeriod,
            p.y - std::floor(p.y / texturePeriod) * texturePeriod,
            p.z - std::floor(p.z / texturePeriod) * texturePeriod};
}
double daylightFactor(Vec3 sun, float sunIntensity) {
    return .025 + .975 * smooth(-0.10, 0.25, double(sun.y)) *
                      double(std::clamp(sunIntensity / .83f, 0.f, 1.f));
}
void writeVec4(float dst[4], Vec3 v, float w) {
    dst[0] = float(v.x);
    dst[1] = float(v.y);
    dst[2] = float(v.z);
    dst[3] = w;
}
float srgbChToLinear(double c) {
    double v = std::clamp(c, 0., 1.);
    return float(v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
}
Vec3 srgbVecToLinear(Vec3 c) {
    return {srgbChToLinear(c.x), srgbChToLinear(c.y), srgbChToLinear(c.z)};
}

constexpr auto kDebugVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec4 aColor;
layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};
uniform vec3 camPos;
out vec4 vColor;
void main() {
    vec3 p = aPos - camPos;
    vec3 forward = forwardAspect.xyz;
    float aspect = forwardAspect.w;
    vec3 right = rightFocal.xyz;
    float focal = rightFocal.w;
    float depth = dot(p, forward);
    gl_Position = vec4(dot(p, right) * focal / aspect,
                       dot(p, cross(right, forward)) * focal,
                       projParams.x * depth + projParams.y,
                       depth);
    vColor = aColor;
})";

constexpr auto kDebugFS = R"(#version 330 core
in vec4 vColor;
uniform int outputLinear;
out vec4 pixel;
void main() {
    vec3 c = vColor.rgb;
    if (outputLinear != 0)
        c = pow(max(c, vec3(0.0)), vec3(2.2));
    pixel = vec4(c, vColor.a);
})";
} // namespace

bool Renderer::AssetKey::operator<(const AssetKey &o) const {
    auto cmp = [](const auto &a, const auto &b) {
        if (a.owner_before(b))
            return -1;
        if (b.owner_before(a))
            return 1;
        return 0;
    };
    if (int c = cmp(mesh, o.mesh); c != 0)
        return c < 0;
    if (int c = cmp(uvs, o.uvs); c != 0)
        return c < 0;
    return cmp(skin, o.skin) < 0;
}

bool Renderer::BatchKey::operator<(const BatchKey &o) const {
    return std::tie(mesh, albedoTex, roughTex, normalTex, heightTex, emissiveTex, aoTex, roughness,
                    metallic, uvScale, normalStrength, heightScale, aoStrength, emissiveR,
                    emissiveG, emissiveB, opacity, alphaCutoff, alphaMode, blendStyle, pbr,
                    triplanar, doubleSided, flipped, isWater, packedMr) <
           std::tie(o.mesh, o.albedoTex, o.roughTex, o.normalTex, o.heightTex, o.emissiveTex,
                    o.aoTex, o.roughness, o.metallic, o.uvScale, o.normalStrength, o.heightScale,
                    o.aoStrength, o.emissiveR, o.emissiveG, o.emissiveB, o.opacity, o.alphaCutoff,
                    o.alphaMode, o.blendStyle, o.pbr, o.triplanar, o.doubleSided, o.flipped,
                    o.isWater, o.packedMr);
}

Renderer::Renderer(GlFunctions &api)
    : gl(api), scene(api, shaders::vertex, shaders::fragment.c_str()),
      sky(api, shaders::skyVertex, shaders::skyFragment),
      depthOnly(api, shaders::vertex, shaders::depthFragment),
      particleProg(api, shaders::particleVertex, shaders::particleFragment),
      trailProg(api, shaders::trailVertex, shaders::trailFragment),
      debugProg(api, kDebugVS, kDebugFS), shadowMap(api), skyProbe(api),
      textures(api), planarTarget(api), sphere(api), box(api), skyTriangle(api), trailGpu(api) {
    resolveLocs();
    gl.GenBuffers(1, &frameUbo);
    gl.BindBuffer(UniformBuffer, frameUbo);
    gl.BufferData(UniformBuffer, sizeof(FrameBlock), nullptr, StreamDraw);
    gl.BindBufferBase(UniformBuffer, 0, frameUbo);

    gl.GenBuffers(1, &boneUbo);
    gl.BindBuffer(UniformBuffer, boneUbo);
    std::vector<float> identityBones(Skeleton::maxBones * 16, 0.f);
    for (std::size_t i = 0; i < Skeleton::maxBones; ++i)
        identityBones[i * 16 + 0] = identityBones[i * 16 + 5] = identityBones[i * 16 + 10] =
            identityBones[i * 16 + 15] = 1.f;
    gl.BufferData(UniformBuffer, std::ptrdiff_t(boneUboBytes), identityBones.data(), StreamDraw);
    gl.BindBufferBase(UniformBuffer, 1, boneUbo);
    gl.BindBuffer(UniformBuffer, 0);

    gl.GenBuffers(1, &instanceVbo);
    gl.BindBuffer(ArrayBuffer, instanceVbo);
    instanceVboCapacity = 256 * sizeof(InstanceGpu);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(instanceVboCapacity), nullptr, StreamDraw);
    gl.BindBuffer(ArrayBuffer, 0);

    initParticleQuad();

    gl.GenVertexArrays(1, &debugVao);
    gl.GenBuffers(1, &debugVbo);
    gl.BindVertexArray(debugVao);
    gl.BindBuffer(ArrayBuffer, debugVbo);
    debugVboCapacity = 512 * sizeof(DebugVertex);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(debugVboCapacity), nullptr, StreamDraw);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(DebugVertex), nullptr);
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(DebugVertex),
                           reinterpret_cast<const void *>(3 * sizeof(float)));
    gl.BindVertexArray(0);
    gl.BindBuffer(ArrayBuffer, 0);

    sphere.uploadWelded(ChunkMesher::sphere());
    Mesh cube;
    ChunkMesher::box(cube, {{}, {1, 1, 1}}, {.86, .48, .2});
    box.uploadWelded(cube);
    skyTriangle.upload({{-1, -1, 0, 0, 0, 0, 0, 0, 0},
                        {3, -1, 0, 0, 0, 0, 0, 0, 0},
                        {-1, 3, 0, 0, 0, 0, 0, 0, 0}});
}
Renderer::~Renderer() {
    for (auto &[_, tg] : terrainGpus) {
        if (tg.splatTex)
            glDeleteTextures(1, &tg.splatTex);
    }
    terrainGpus.clear();
    if (debugVbo)
        gl.DeleteBuffers(1, &debugVbo);
    if (debugVao)
        gl.DeleteVertexArrays(1, &debugVao);
    if (particleInstanceVbo)
        gl.DeleteBuffers(1, &particleInstanceVbo);
    if (particleQuadVbo)
        gl.DeleteBuffers(1, &particleQuadVbo);
    if (particleQuadVao)
        gl.DeleteVertexArrays(1, &particleQuadVao);
    if (frameUbo)
        gl.DeleteBuffers(1, &frameUbo);
    if (boneUbo)
        gl.DeleteBuffers(1, &boneUbo);
    if (instanceVbo)
        gl.DeleteBuffers(1, &instanceVbo);
}

void Renderer::initParticleQuad() {
    static constexpr float quad[12] = {
        -0.5f, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f,
    };
    gl.GenVertexArrays(1, &particleQuadVao);
    gl.GenBuffers(1, &particleQuadVbo);
    gl.GenBuffers(1, &particleInstanceVbo);

    gl.BindVertexArray(particleQuadVao);
    gl.BindBuffer(ArrayBuffer, particleQuadVbo);
    gl.BufferData(ArrayBuffer, sizeof(quad), quad, StaticDraw);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    gl.BindBuffer(ArrayBuffer, particleInstanceVbo);
    particleVboCapacity = 512 * sizeof(ParticleGpu);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(particleVboCapacity), nullptr, StreamDraw);
    for (unsigned i = 0; i < 3; ++i) {
        GLuint loc = 1 + i;
        gl.EnableVertexAttribArray(loc);
        gl.VertexAttribDivisor(loc, 1);
        gl.VertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, sizeof(ParticleGpu),
                               reinterpret_cast<const void *>(std::size_t(i) * 4 * sizeof(float)));
    }
    gl.BindVertexArray(0);
    gl.BindBuffer(ArrayBuffer, 0);
}

void Renderer::resolveLocs() {
    scene.bindUniformBlock("FrameBlock", 0);
    depthOnly.bindUniformBlock("FrameBlock", 0);
    particleProg.bindUniformBlock("FrameBlock", 0);
    trailProg.bindUniformBlock("FrameBlock", 0);
    debugProg.bindUniformBlock("FrameBlock", 0);
    scene.bindUniformBlock("BoneBlock", 1);
    depthOnly.bindUniformBlock("BoneBlock", 1);

    // Bind static sampler units once at shader initialization.
    scene.use();
    scene.integer("sunDepth0", 0);
    scene.integer("sunDepth1", 1);
    scene.integer("albedoMap", 2);
    scene.integer("roughnessMap", 3);
    scene.integer("detailMap", 4);
    scene.integer("skyEnv", 5);
    scene.integer("localEnv", 6);
    scene.integer("planarTex", 7);
    scene.integer("normalMap", 8);
    scene.integer("heightMap", 9);
    scene.integer("emissiveMap", 10);
    scene.integer("aoMap", 11);

    depthOnly.use();
    depthOnly.integer("albedoMap", 2);

    particleProg.use();
    particleProg.integer("spriteTex", 2);

    sceneLocs = {
        scene.uniformLocation("offset"),          scene.uniformLocation("col0"),
        scene.uniformLocation("col1"),            scene.uniformLocation("col2"),
        scene.uniformLocation("worldOriginMod"),  scene.uniformLocation("tint"),
        scene.uniformLocation("emission"),        scene.uniformLocation("localProbeBlend"),
        scene.uniformLocation("depthPass"),       scene.uniformLocation("instanced"),
        scene.uniformLocation("skinned"),         scene.uniformLocation("roughness"),
        scene.uniformLocation("metallic"),        scene.uniformLocation("uvScale"),
        scene.uniformLocation("normalStrength"),  scene.uniformLocation("heightScale"),
        scene.uniformLocation("aoStrength"),      scene.uniformLocation("emissiveColor"),
        scene.uniformLocation("opacity"),         scene.uniformLocation("alphaCutoff"),
        scene.uniformLocation("alphaMode"),       scene.uniformLocation("pbrEnabled"),
        scene.uniformLocation("terrainMode"),     scene.uniformLocation("useTriplanar"),
        scene.uniformLocation("hasAlbedoMap"),    scene.uniformLocation("hasRoughnessMap"),
        scene.uniformLocation("hasUv"),           scene.uniformLocation("planarWater"),
        scene.uniformLocation("hasNormalMap"),    scene.uniformLocation("hasHeightMap"),
        scene.uniformLocation("hasEmissiveMap"),  scene.uniformLocation("hasAoMap"),
        scene.uniformLocation("packedMr"),
    };
    depthLocs = {
        depthOnly.uniformLocation("offset"),      depthOnly.uniformLocation("col0"),
        depthOnly.uniformLocation("col1"),        depthOnly.uniformLocation("col2"),
        depthOnly.uniformLocation("depthPass"),   depthOnly.uniformLocation("instanced"),
        depthOnly.uniformLocation("skinned"),     depthOnly.uniformLocation("uvScale"),
        depthOnly.uniformLocation("alphaCutoff"), depthOnly.uniformLocation("alphaTest"),
    };
    skyLocs = {
        sky.uniformLocation("forward"),          sky.uniformLocation("right"),
        sky.uniformLocation("sunDirection"),     sky.uniformLocation("sunlight"),
        sky.uniformLocation("horizonColor"),     sky.uniformLocation("zenithColor"),
        sky.uniformLocation("heightFogColor"),   sky.uniformLocation("aspect"),
        sky.uniformLocation("focal"),            sky.uniformLocation("timeSec"),
        sky.uniformLocation("cloudCoverage"),    sky.uniformLocation("cloudSpeed"),
        sky.uniformLocation("heightFogDensity"), sky.uniformLocation("linearOutput"),
        sky.uniformLocation("nightStars"),
    };
    particleLocs = {
        particleProg.uniformLocation("spriteTex"),
        particleProg.uniformLocation("isAdditive"),
    };
}

void Renderer::observe(WorldState &world) {
    terrainSeed = world.router.seeds().world;
    connections.push_back(world.loaded.observe([this](const OnChunkLoaded &e) {
        if (e.chunk.dirtyMesh && e.mesh) {
            upload(e.chunk.coord, *e.mesh);
        }
    }));
    connections.push_back(world.unloaded.observe([this](const OnChunkUnloaded &e) {
        auto node = tiles.extract(e.coord);
        if (!node.empty()) {
            if (retirements.size() == EventQueue::Capacity)
                retirements.dispatch(1);
            auto retired = std::make_shared<decltype(node)>(std::move(node));
            retirements.post([retired] {});
        }
    }));
    connections.push_back(world.regenerated.observe([this](const OnSeedsRegenerated &e) {
        terrainSeed = e.seeds.world;
        textures.evictProceduralExcept(terrainSeed);
    }));
}
void Renderer::upload(Coord c, const Mesh &mesh) {
    tiles.try_emplace(c, gl).first->second.uploadWelded(mesh);
}
void Renderer::release(Coord c) { tiles.erase(c); }
GpuMesh &Renderer::ensureAsset(const MeshAsset &asset, const UvAsset &uvs,
                               const SkinDataPtr &skin) {
    AssetKey key{asset, uvs, skin};
    auto [it, fresh] = assets.try_emplace(key, gl);
    if (fresh) {
        std::span<const float> uvSpan;
        if (uvs)
            uvSpan = *uvs;
        it->second.uploadWelded(*asset, uvSpan, skin.get());
    }
    return it->second;
}

Renderer::BatchKey Renderer::buildBatchKey(GpuMesh &gpu, const MaterialAsset *mat, bool allowPbr,
                                           bool doubleSided, bool flipped, bool skipTextures) {
    BatchKey key;
    key.mesh = &gpu;
    key.roughness = mat ? mat->roughness : .85f;
    key.metallic = mat ? mat->metallic : 0.f;
    key.uvScale = mat ? mat->uvScale : 1.f;
    key.normalStrength = mat ? mat->normalStrength : 1.f;
    key.heightScale = mat ? mat->heightScale : 0.f;
    key.aoStrength = mat ? mat->aoStrength : 1.f;
    key.opacity = mat ? mat->opacity : 1.f;
    key.alphaCutoff = mat ? mat->alphaCutoff : .5f;
    key.alphaMode = mat ? mat->alphaMode : AlphaMode::Opaque;
    key.blendStyle = mat ? mat->blendStyle : BlendStyle::Alpha;
    if (mat) {
        key.emissiveR = float(mat->emissiveColor.x);
        key.emissiveG = float(mat->emissiveColor.y);
        key.emissiveB = float(mat->emissiveColor.z);
    }
    key.pbr = allowPbr || mat != nullptr;
    key.triplanar = mat ? mat->triplanar : false;
    key.doubleSided = doubleSided || (mat && mat->doubleSided);
    key.flipped = flipped;
    key.isWater = mat && mat->planarReflection;
    key.packedMr = mat && mat->metallicRoughnessPacked;
    if (mat && !skipTextures) {
        key.albedoTex = mat->customAlbedo
                            ? textures.get(mat->customAlbedo)
                            : (mat->texture != ProceduralTexture::None
                                   ? textures.get(mat->texture, terrainSeed)
                                   : 0);
        key.roughTex = mat->customRoughness ? textures.get(mat->customRoughness) : 0;
        key.normalTex = mat->customNormal
                            ? textures.get(mat->customNormal)
                            : ((mat->proceduralRelief && mat->texture != ProceduralTexture::None)
                                   ? textures.getNormal(mat->texture, terrainSeed)
                                   : 0);
        key.heightTex = mat->customHeight
                            ? textures.get(mat->customHeight)
                            : ((mat->proceduralRelief && mat->heightScale > 0.f &&
                                mat->texture != ProceduralTexture::None)
                                   ? textures.getHeight(mat->texture, terrainSeed)
                                   : 0);
        key.emissiveTex = mat->customEmissive ? textures.get(mat->customEmissive) : 0;
        key.aoTex = mat->customAo ? textures.get(mat->customAo) : 0;
    } else if (mat && skipTextures && key.alphaMode == AlphaMode::Mask && mat->customAlbedo) {
        key.albedoTex = textures.get(mat->customAlbedo);
    }
    return key;
}

void Renderer::uploadInstances(std::span<const InstanceGpu> data) {
    if (data.empty())
        return;
    std::size_t bytes = data.size() * sizeof(InstanceGpu);
    gl.BindBuffer(ArrayBuffer, instanceVbo);
    if (bytes > instanceVboCapacity)
        instanceVboCapacity = std::max(bytes, instanceVboCapacity * 2);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(instanceVboCapacity), nullptr, StreamDraw);
    gl.BufferSubData(ArrayBuffer, 0, std::ptrdiff_t(bytes), data.data());
}

void Renderer::uploadParticles(std::span<const ParticleGpu> data) {
    if (data.empty())
        return;
    std::size_t bytes = data.size() * sizeof(ParticleGpu);
    gl.BindBuffer(ArrayBuffer, particleInstanceVbo);
    if (bytes > particleVboCapacity)
        particleVboCapacity = std::max(bytes, particleVboCapacity * 2);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(particleVboCapacity), nullptr, StreamDraw);
    gl.BufferSubData(ArrayBuffer, 0, std::ptrdiff_t(bytes), data.data());
}

std::size_t Renderer::auxTargetBytes() const {
    std::size_t total = shadowMap.bytes() + skyProbe.bytes() + planarTarget.bytes() +
                        instanceVboCapacity + particleVboCapacity + boneUboBytes;
    for (auto &[_, probe] : localProbes)
        total += probe->bytes();
    return total;
}

void Renderer::populateLights(FrameBlock &blk, const Camera &cam, Vec3 forward,
                              const Scene *entities) {
    struct Candidate {
        const PointLightComponent *lamp = nullptr;
        Vec3 worldPos{};
        double score = -1;
    };
    std::array<Candidate, 8> best{};
    size_t count = 0;
    if (entities) {
        for (const auto &e : entities->entities()) {
            const auto *lampPtr = e.tryGet<PointLightComponent>();
            if (!e.active() || !lampPtr || lampPtr->range <= 0 || lampPtr->intensity <= 0)
                continue;
            const auto &lamp = *lampPtr;
            Vec3 worldPos = e.parentId()
                                ? entities->worldTransform(e, entities->interpolateTransforms).position
                                : e.transform().position;
            Vec3 delta = worldPos - cam.position;
            double along = dot(delta, forward);
            if (along < -double(lamp.range))
                continue;
            double clampedAlong = std::clamp(along, 0., std::max(12., double(lamp.range) * 2.5));
            Vec3 closest = forward * float(clampedAlong);
            double distToView = length(delta - closest);
            double distCam = length(delta);
            double effDist = std::min(distToView, distCam);
            double reach = std::max(0., 1. - effDist / (double(lamp.range) * 2.2));
            double peakColor = std::max({lamp.color.x, lamp.color.y, lamp.color.z});
            double inFrontBoost = along >= 0 ? 1.5 : .65;
            double score = double(lamp.intensity) * peakColor * (reach * reach + .02) *
                           inFrontBoost / (1. + .04 * distCam);
            size_t pos = 0;
            while (pos < count && best[pos].score >= score)
                ++pos;
            if (pos == best.size())
                continue;
            count = std::min(count + 1, best.size());
            for (size_t k = count - 1; k > pos; --k)
                best[k] = best[k - 1];
            best[pos] = {lampPtr, worldPos, score};
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const auto &lamp = *best[i].lamp;
        writeVec4(blk.lampPosRange[i], best[i].worldPos - cam.position, lamp.range);
        writeVec4(blk.lampColInner[i], lamp.color * lamp.intensity, lamp.innerConeCos);
        writeVec4(blk.lampDirOuter[i], unit(lamp.direction, {0, -1, 0}), lamp.outerConeCos);
    }
    blk.lightMeta[0] = float(count);
    blk.lightMeta[1] = blk.lightMeta[2] = blk.lightMeta[3] = 0.f;
}

void Renderer::extractFrame(const Camera &cam, const Scene *entities, bool allowPbr) {
    frameItems.clear();
    translucentItems.clear();
    skinnedItems.clear();
    translucentSkinnedItems.clear();
    if (!entities) {
        instancedCaches.clear();
        return;
    }
    for (auto it = instancedCaches.begin(); it != instancedCaches.end();) {
        auto e = entities->find(it->first);
        if (!e || !e.has<InstancedMeshComponent>())
            it = instancedCaches.erase(it);
        else
            ++it;
    }

    const bool interp = entities->interpolateTransforms;
    frameItems.reserve(entities->entities().size());
    for (auto &e : entities->entities()) {
        if (!e.active())
            continue;
        if (const auto *mp = e.tryGet<MeshComponent>(); mp && mp->visible && mp->asset) {
            const auto &m = *mp;
            WorldTransform wt = entities->worldTransform(e, interp);
            Vec3 rel = wt.position - cam.position;
            double distSq = dot(rel, rel);
            double dist = std::sqrt(distSq);
            auto [meshAsset, uvAsset] =
                m.lods.empty() ? std::pair<const MeshAsset &, const UvAsset &>{m.asset, m.uvs}
                               : m.selectLod(dist);
            const auto *smcPtr = e.tryGet<SkinnedMeshComponent>();
            const bool isSkinned = smcPtr && smcPtr->skeleton && m.skin &&
                                   m.skin->validFor(meshAsset->size());
            GpuMesh &gpu = ensureAsset(meshAsset, uvAsset, isSkinned ? m.skin : SkinDataPtr{});
            const MaterialAsset *mat = m.material.get();
            BatchKey key = buildBatchKey(gpu, mat, allowPbr, m.doubleSided, wt.determinant() < 0.);

            Vec3 tint = mat ? Vec3{m.tint.x * mat->baseColor.x, m.tint.y * mat->baseColor.y,
                                   m.tint.z * mat->baseColor.z}
                            : m.tint;
            float emission = m.emission + (mat ? mat->emission : 0.f);
            double boundRadius = double(gpu.boundingRadius()) * wt.maxAxisScale();
            ExtractedItem extracted{key, wt, tint, emission, boundRadius, distSq, m.maxDrawDistance,
                                    m.shadowMaxDistance, m.castsShadow};
            const bool isBlend = key.alphaMode == AlphaMode::Blend;

            if (isSkinned) {
                SkinnedItem sk;
                sk.item = std::move(extracted);
                const auto &smc = *smcPtr;
                const auto &bones = smc.skeleton->bones;
                std::size_t nBones = std::min<std::size_t>(bones.size(), Skeleton::maxBones);
                sk.boneFloats.resize(nBones * 16);
                if (!smc.boneEntities.empty()) {
                    Mat4 invMesh = inverseAffine(wt.toMat4());
                    for (std::size_t b = 0; b < nBones; ++b) {
                        Mat4 mBone{1.f};
                        if (b < smc.boneEntities.size() && smc.boneEntities[b] != 0) {
                            if (auto be = entities->find(smc.boneEntities[b])) {
                                Mat4 bw = entities->worldTransform(be, interp).toMat4();
                                mBone = invMesh * bw * bones[b].inverseBind;
                            }
                        }
                        mat4ToFloat(mBone, sk.boneFloats.data() + b * 16);
                    }
                } else {
                    for (std::size_t b = 0; b < nBones; ++b) {
                        const Mat4 mBone = (b < smc.palette.size()) ? smc.palette[b] : Mat4{1.f};
                        mat4ToFloat(mBone, sk.boneFloats.data() + b * 16);
                    }
                }
                sk.item.boundRadius *= 1.75;
                if (isBlend)
                    translucentSkinnedItems.push_back(std::move(sk));
                else
                    skinnedItems.push_back(std::move(sk));
            } else if (isBlend) {
                translucentItems.push_back(std::move(extracted));
            } else {
                frameItems.push_back(std::move(extracted));
            }
        }
        if (auto *imp = e.tryGet<InstancedMeshComponent>();
            imp && imp->visible && imp->asset && !imp->instances.empty()) {
            auto &im = *imp;
            GpuMesh &gpu = ensureAsset(im.asset, im.uvs);
            WorldTransform parentWt = entities->worldTransform(e, interp);
            auto &cache = instancedCaches[e.uuid()];
            bool parentMoved = !cache.initialized ||
                               cache.lastEntityWorld.position != parentWt.position ||
                               cache.lastEntityWorld.col0 != parentWt.col0 ||
                               cache.lastEntityWorld.col1 != parentWt.col1 ||
                               cache.lastEntityWorld.col2 != parentWt.col2;
            if (im.dirty || parentMoved) {
                im.dirty = false;
                cache.lastEntityWorld = parentWt;
                cache.initialized = true;
                cache.items.clear();
                cache.items.reserve(im.instances.size());
                const MaterialAsset *mat = im.material.get();
                Vec3 matBase = mat ? mat->baseColor : Vec3{1, 1, 1};
                float matEm = mat ? mat->emission : 0.f;
                const double localR = double(gpu.boundingRadius());
                for (const auto &inst : im.instances) {
                    TransformComponent tc;
                    tc.position = inst.position;
                    tc.rotation = inst.rotation;
                    tc.scale = inst.scale;
                    WorldTransform wt = WorldTransform::compose(parentWt, tc.toWorld());
                    Vec3 t{inst.tint.x * matBase.x, inst.tint.y * matBase.y,
                           inst.tint.z * matBase.z};
                    cache.items.push_back({wt, t, float(inst.emission + matEm),
                                           localR * double(wt.maxAxisScale()),
                                           double(wt.determinant()) < 0.0});
                }
                cache.clusters.clear();
                constexpr std::size_t clusterSize = 64;
                for (std::size_t start = 0; start < cache.items.size(); start += clusterSize) {
                    std::size_t end = std::min(start + clusterSize, cache.items.size());
                    Vec3 lo = cache.items[start].world.position, hi = lo;
                    double maxR = 0;
                    for (std::size_t i = start; i < end; ++i) {
                        const auto &p = cache.items[i].world.position;
                        lo.x = std::min(lo.x, p.x);
                        lo.y = std::min(lo.y, p.y);
                        lo.z = std::min(lo.z, p.z);
                        hi.x = std::max(hi.x, p.x);
                        hi.y = std::max(hi.y, p.y);
                        hi.z = std::max(hi.z, p.z);
                        maxR = std::max(maxR, cache.items[i].boundRadius);
                    }
                    Vec3 center = (lo + hi) * 0.5f;
                    double radius = length(hi - center) + maxR;
                    cache.clusters.push_back({center, radius, start, end - start});
                }
            }
        }
    }
}

void Renderer::render(const Camera &cam, std::span<const RigidBody> bodies, unsigned width,
                      unsigned height, int radius, bool wire, const Scene *entities) {
    renderView(cam, bodies, {width, height}, double(width) / std::max(1u, height), radius, wire,
               entities);
}
void Renderer::render(const Camera &cam, std::span<const RigidBody> bodies, const FrameSize &frame,
                      int radius, bool wire, const Scene *entities) {
    renderView(cam, bodies, frame.scene, frame.aspect, radius, wire, entities);
}

void Renderer::updateLocalProbes(const Scene *entities, std::span<const RigidBody> bodies,
                                 int radius) {
    if (!entities) {
        localProbes.clear();
        return;
    }
    for (auto it = localProbes.begin(); it != localProbes.end();) {
        Entity e = entities->find(it->first);
        if (!e || !e.has<ReflectionProbeComponent>())
            it = localProbes.erase(it);
        else
            ++it;
    }
    GLint prevDraw = 0;
    glGetIntegerv(DrawFramebufferBinding, &prevDraw);
    Projection cubeProj = Projection::perspective(1.0, .08, 250.);
    for (const auto &e : entities->entities()) {
        Entity mutE = e;
        auto *rpPtr = mutE.tryGet<ReflectionProbeComponent>();
        if (!e.active() || !rpPtr)
            continue;
        auto &rp = *rpPtr;
        auto [it, created] = localProbes.try_emplace(e.id(), nullptr);
        if (created)
            it->second = std::make_unique<SkyProbe>(gl, SkyProbe::resolution);
        if (!rp.dirty && !created)
            continue;
        rp.dirty = false;
        Camera probeCam;
        probeCam.position = entities->worldTransform(e, false).position;
        for (int f = 0; f < 6; ++f) {
            Vec3 fwd, rgt;
            it->second->beginFace(f, fwd, rgt);
            renderPass(probeCam, fwd, rgt, bodies,
                       {unsigned(SkyProbe::resolution), unsigned(SkyProbe::resolution)}, 1.0,
                       cubeProj, radius, false, entities, true, true, true, {0, 0, 0, 1}, false,
                       false, false);
        }
        it->second->finishMipmaps();
    }
    gl.BindFramebuffer(DrawFramebuffer, GLuint(prevDraw));
}

void Renderer::updatePlanarReflection(const Camera &cam, std::span<const RigidBody> bodies,
                                      PixelSize sceneSize, double aspect, const Projection &lens,
                                      int radius, const Scene *entities, double waterY) {
    const auto &lighting = entities ? entities->lighting : defaultLighting;
    PixelSize refSize{std::max(1u, sceneSize.x / 2), std::max(1u, sceneSize.y / 2)};
    bool resized = planarTarget.resize(refSize, 1, true);
    unsigned interval = std::max(1u, lighting.planarReflectionInterval);
    bool shouldUpdate = resized || !hasPlanarImage || (planarCounter % interval == 0);
    ++planarCounter;
    if (!shouldUpdate)
        return;

    GLint prevDraw = 0;
    glGetIntegerv(DrawFramebufferBinding, &prevDraw);
    Camera refCam = cam;
    refCam.position.y = 2. * waterY - cam.position.y;
    refCam.pitch = -cam.pitch;
    planarTarget.bind();
    Vec4Clip clip{0.f, 1.f, 0.f, float(refCam.position.y - waterY + .02)};
    renderPass(refCam, refCam.forward(), refCam.right(), bodies, refSize, aspect, lens, radius,
               false, entities, true, true, true, clip, true, false, false);
    gl.BindFramebuffer(DrawFramebuffer, GLuint(prevDraw));
    hasPlanarImage = true;
}

void Renderer::renderView(const Camera &cam, std::span<const RigidBody> bodies, PixelSize viewport,
                          double aspect, int radius, bool wire, const Scene *entities) {
    const auto &lighting = entities ? entities->lighting : defaultLighting;
    const auto &lens =
        projectionOverride ? *projectionOverride : (entities ? entities->rig.projection : defaultProjection);
    std::erase_if(assets, [](const auto &entry) {
        return entry.first.mesh.use_count() == 1 ||
               (entry.first.uvs && entry.first.uvs.use_count() == 1) ||
               (entry.first.skin && entry.first.skin.use_count() == 1);
    });
    textures.prune();

    const auto sun = unit(lighting.sunDirection);
    const auto sunlight = lighting.sunColor * std::max(0.f, lighting.sunIntensity);
    const double daylight = daylightFactor(sun, lighting.sunIntensity);
    skyProbe.updateSky(sky, skyTriangle, sun, sunlight, lighting.horizonColor * float(daylight),
                       lighting.zenithColor * float(daylight), float(elapsedTime),
                       lighting.cloudCoverage, lighting.cloudSpeed, lighting.nightStars,
                       lighting.heightFogColor, lighting.heightFogDensity);

    extractFrame(cam, entities, linearOutput);
    updateLocalProbes(entities, bodies, radius);

    bool needsPlanar = false;
    double waterY = 0;
    for (const auto &item : frameItems) {
        if (item.key.isWater) {
            needsPlanar = true;
            waterY = item.world.position.y;
            break;
        }
    }
    if (needsPlanar) {
        updatePlanarReflection(cam, bodies, viewport, aspect, lens, radius, entities, waterY);
    } else if (!planarTarget.size().empty()) {
        planarTarget.resize({});
        hasPlanarImage = false;
    }

    renderPass(cam, cam.forward(), cam.right(), bodies, viewport, aspect, lens, radius, wire,
               entities, linearOutput, linearOutput, false, {0, 0, 0, 1}, false, true,
               depthPrePass && !wire);
}

void Renderer::renderPass(const Camera &cam, Vec3 forward, Vec3 right,
                          std::span<const RigidBody> bodies, PixelSize viewport, double aspect,
                          const Projection &lens, int radius, bool wire, const Scene *entities,
                          bool outputLinear, bool allowPbr, bool skipPlanar, Vec4Clip clipPlane,
                          bool useClipPlane, bool useShadows, bool allowPrePass) {
    const auto &lighting = entities ? entities->lighting : defaultLighting;
    const auto sun = unit(lighting.sunDirection);
    const auto sunlight = lighting.sunColor * std::max(0.f, lighting.sunIntensity);
    const double daylight = daylightFactor(sun, lighting.sunIntensity);
    const int cascadeCount = std::clamp(lighting.shadowCascades, 1, ShadowMap::maxCascades);

    auto makeBasis = [&](double range) {
        range = std::max(1., range);
        auto lx = unit(cross(std::abs(sun.y) > .99 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, sun));
        auto ly = cross(sun, lx);
        const double texel = 2 * range / double(shadowMap.resolution());
        Vec3 snap{std::remainder(dot(cam.position, lx), texel) / range,
                  std::remainder(dot(cam.position, ly), texel) / range, 0};
        return LightBasis{lx * float(1.0 / range), ly * float(1.0 / range),
                          sun * float(-0.5 / range), snap, range};
    };

    bool shadows = useShadows && lighting.shadows && lighting.sunIntensity > 0;
    if (shadows)
        shadowMap.resize(GLsizei(lighting.shadowResolution), cascadeCount);
    double farRange = std::max(1., double(lighting.shadowRange));
    double nearRange =
        cascadeCount == 2 ? std::clamp(double(lighting.shadowNearRange), 2., farRange * .6)
                          : farRange;
    LightBasis basis0 = makeBasis(nearRange);
    LightBasis basis1 = makeBasis(farRange);

    FrameBlock blk{};
    writeVec4(blk.forwardAspect, forward, float(aspect));
    writeVec4(blk.rightFocal, right, float(lens.focal));
    blk.projParams[0] = lens.depthScale;
    blk.projParams[1] = lens.depthBias;
    blk.projParams[2] = 1.f / float(std::max(1u, viewport.x));
    blk.projParams[3] = 1.f / float(std::max(1u, viewport.y));
    writeVec4(blk.sunDirTime, sun, float(elapsedTime));
    writeVec4(blk.sunlightHorizon, sunlight,
              float(radius * Side) * std::max(.01f, lighting.fogDistanceScale));
    writeVec4(blk.ambientEnv, lighting.ambient * float(daylight),
              std::max(0.f, lighting.environmentReflections));
    writeVec4(blk.groundFillFlags, lighting.groundFill * float(daylight), outputLinear ? 1.f : 0.f);
    writeVec4(blk.fogShadowFlags, lighting.horizonColor * float(daylight),
              float((shadows ? 1 : 0) | (cascadeCount << 1)));
    blk.clipPlane[0] = clipPlane.x;
    blk.clipPlane[1] = clipPlane.y;
    blk.clipPlane[2] = clipPlane.z;
    blk.clipPlane[3] = clipPlane.w;
    writeVec4(blk.lightX0SnapX, basis0.x, float(basis0.snap.x));
    writeVec4(blk.lightY0SnapY, basis0.y, float(basis0.snap.y));
    writeVec4(blk.lightZ0SnapZ, basis0.z, float(basis0.snap.z));
    writeVec4(blk.lightX1SnapX, basis1.x, float(basis1.snap.x));
    writeVec4(blk.lightY1SnapY, basis1.y, float(basis1.snap.y));
    writeVec4(blk.lightZ1SnapZ, basis1.z, float(basis1.snap.z));
    populateLights(blk, cam, forward, entities);
    blk.heightFogParams[0] = std::max(0.f, lighting.heightFogDensity);
    blk.heightFogParams[1] = lighting.heightFogBase;
    blk.heightFogParams[2] = std::max(0.001f, lighting.heightFogFalloff);
    blk.heightFogParams[3] = float(cam.position.y);
    writeVec4(blk.heightFogColorSun, lighting.heightFogColor,
              std::max(0.f, lighting.heightFogSunInscatter));
    blk.skyMeta[0] = std::clamp(lighting.cloudCoverage, 0.f, 1.f);
    blk.skyMeta[1] = lighting.cloudSpeed;
    blk.skyMeta[2] = lighting.nightStars ? 1.f : 0.f;
    blk.skyMeta[3] = 0.f;

    gl.BindBufferBase(UniformBuffer, 0, frameUbo);
    gl.BindBufferBase(UniformBuffer, 1, boneUbo);

    // 1. Shadow pass (1 or 2 stabilized cascades, instanced, alpha-cutout & skinned).
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    if (shadows) {
        if (stats && !skipPlanar)
            stats->begin(GpuPass::Shadow);
        GLint target = 0;
        glGetIntegerv(DrawFramebufferBinding, &target);
        depthOnly.use();
        gl.Uniform1i(depthLocs.depthPass, 1);
        gl.Uniform1i(depthLocs.skinned, 0);
        gl.Uniform1i(depthLocs.alphaTest, 0);
        gl.ActiveTexture(Texture0 + 2);
        glBindTexture(GL_TEXTURE_2D, textures.whiteTexture());

        FrameBlock shadowBlk = blk;
        shadowBlk.clipPlane[0] = shadowBlk.clipPlane[1] = shadowBlk.clipPlane[2] = 0.f;
        shadowBlk.clipPlane[3] = 1.f;
        for (int c = 0; c < cascadeCount; ++c) {
            const auto &b = c == 0 ? basis0 : basis1;
            writeVec4(shadowBlk.lightX0SnapX, b.x, float(b.snap.x));
            writeVec4(shadowBlk.lightY0SnapY, b.y, float(b.snap.y));
            writeVec4(shadowBlk.lightZ0SnapZ, b.z, float(b.snap.z));
            gl.BindBuffer(UniformBuffer, frameUbo);
            gl.BufferSubData(UniformBuffer, 0, sizeof(FrameBlock), &shadowBlk);
            shadowMap.begin(c);
            drawGeometry(cam, bodies, entities, 1, &b, nullptr, true, false, !skipPlanar, nullptr,
                         {}, 0, 0);
        }
        gl.BindFramebuffer(DrawFramebuffer, GLuint(target));
    }

    gl.BindBuffer(UniformBuffer, frameUbo);
    gl.BufferSubData(UniformBuffer, 0, sizeof(FrameBlock), &blk);

    if (stats && !skipPlanar)
        stats->begin(GpuPass::Scene);
    glViewport(0, 0, GLsizei(viewport.x), GLsizei(viewport.y));
    glClear(GL_DEPTH_BUFFER_BIT);

    Frustum frustum = Frustum::fromCamera(forward, right, aspect, lens);

    if (useClipPlane)
        glEnable(ClipDistance0);

    // 2. Optional Depth Pre-Pass for dense overdraw scenes.
    if (allowPrePass) {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        depthOnly.use();
        gl.Uniform1i(depthLocs.depthPass, 2);
        gl.Uniform1i(depthLocs.skinned, 0);
        gl.Uniform1i(depthLocs.alphaTest, 0);
        gl.ActiveTexture(Texture0 + 2);
        glBindTexture(GL_TEXTURE_2D, textures.whiteTexture());
        drawGeometry(cam, bodies, entities, 2, nullptr, &frustum, skipPlanar, false, false, nullptr,
                     {}, 0, 0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
    }

    // 3. Main opaque + alpha-cutout PBR pass (front-to-back, auto-instanced, 6-channel PBR + skin).
    scene.use();
    gl.Uniform1i(sceneLocs.depthPass, 0);
    gl.Uniform1i(sceneLocs.skinned, 0);
    gl.Uniform1f(sceneLocs.opacity, 1.f);
    gl.Uniform1f(sceneLocs.alphaCutoff, .5f);
    gl.Uniform1i(sceneLocs.alphaMode, 0);
    shadowMap.sample(0, Texture0);
    shadowMap.sample(cascadeCount > 1 ? 1 : 0, Texture0 + 1);
    for (GLenum u = 2; u <= 4; ++u) {
        gl.ActiveTexture(Texture0 + u);
        glBindTexture(GL_TEXTURE_2D, textures.whiteTexture());
    }
    skyProbe.bind(Texture0 + 5);

    const SkyProbe *activeLocal = nullptr;
    Vec3 probePos{};
    float probeRadius = 0, probeIntensity = 0;
    if (entities && !localProbes.empty() && !skipPlanar) {
        double bestDist = 1e18;
        for (auto &[id, probe] : localProbes) {
            Entity e = entities->find(id);
            const auto *rp = e ? e.tryGet<ReflectionProbeComponent>() : nullptr;
            if (!rp)
                continue;
            Vec3 p = entities->worldTransform(e, false).position;
            double d = length(p - cam.position);
            if (d < bestDist) {
                bestDist = d;
                activeLocal = probe.get();
                probePos = p;
                probeRadius = rp->radius;
                probeIntensity = rp->intensity;
            }
        }
    }
    if (activeLocal)
        activeLocal->bind(Texture0 + 6);
    else
        skyProbe.bind(Texture0 + 6);

    gl.ActiveTexture(Texture0 + 7);
    glBindTexture(GL_TEXTURE_2D,
                  (!skipPlanar && hasPlanarImage) ? planarTarget.colorTexture()
                                                  : textures.whiteTexture());
    gl.ActiveTexture(Texture0 + 8);
    glBindTexture(GL_TEXTURE_2D, textures.flatNormalTexture());
    gl.ActiveTexture(Texture0 + 9);
    glBindTexture(GL_TEXTURE_2D, textures.whiteTexture());
    gl.ActiveTexture(Texture0 + 10);
    glBindTexture(GL_TEXTURE_2D, textures.blackTexture());
    gl.ActiveTexture(Texture0 + 11);
    glBindTexture(GL_TEXTURE_2D, textures.whiteTexture());

    if (wire)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    drawGeometry(cam, bodies, entities, 0, nullptr, &frustum, skipPlanar, allowPbr, !skipPlanar,
                 activeLocal, probePos, probeRadius, probeIntensity);
    if (wire)
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    // 4. Draw dynamic sky at z = 1.0 with GL_LEQUAL so opaque pixels skip sky shading via Early-Z.
    if (useClipPlane)
        glDisable(ClipDistance0);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    sky.use();
    gl.Uniform3f(skyLocs.forward, float(forward.x), float(forward.y), float(forward.z));
    gl.Uniform3f(skyLocs.right, float(right.x), float(right.y), float(right.z));
    gl.Uniform1f(skyLocs.aspect, float(aspect));
    gl.Uniform1f(skyLocs.focal, float(lens.focal));
    gl.Uniform3f(skyLocs.sunDirection, float(sun.x), float(sun.y), float(sun.z));
    gl.Uniform3f(skyLocs.sunlight, float(sunlight.x), float(sunlight.y), float(sunlight.z));
    gl.Uniform3f(skyLocs.horizonColor, float(lighting.horizonColor.x * daylight),
                 float(lighting.horizonColor.y * daylight),
                 float(lighting.horizonColor.z * daylight));
    gl.Uniform3f(skyLocs.zenithColor, float(lighting.zenithColor.x * daylight),
                 float(lighting.zenithColor.y * daylight),
                 float(lighting.zenithColor.z * daylight));
    gl.Uniform3f(skyLocs.heightFogColor, float(lighting.heightFogColor.x),
                 float(lighting.heightFogColor.y), float(lighting.heightFogColor.z));
    gl.Uniform1f(skyLocs.timeSec, float(elapsedTime));
    gl.Uniform1f(skyLocs.cloudCoverage, lighting.cloudCoverage);
    gl.Uniform1f(skyLocs.cloudSpeed, lighting.cloudSpeed);
    gl.Uniform1f(skyLocs.heightFogDensity, lighting.heightFogDensity);
    gl.Uniform1i(skyLocs.linearOutput, outputLinear ? 1 : 0);
    gl.Uniform1i(skyLocs.nightStars, lighting.nightStars ? 1 : 0);
    skyTriangle.draw();

    if (useClipPlane)
        glEnable(ClipDistance0);

    // 5. Back-to-front sorted Translucent PBR pass (stained glass, water depth, additive holograms).
    if (!wire && (!translucentItems.empty() || !translucentSkinnedItems.empty())) {
        glDepthFunc(GL_LESS);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        scene.use();
        gl.Uniform1i(sceneLocs.depthPass, 0);
        gl.Uniform1i(sceneLocs.terrainMode, 0);
        drawTranslucent(cam, &frustum, skipPlanar, !skipPlanar, activeLocal, probePos, probeRadius,
                        probeIntensity);
        glDisable(GL_BLEND);
    }

    // 6. GPU-Instanced HDR Particles & 3D Ribbon Trails (blend cleanly over world + sky -> bloom!).
    if (!wire && entities) {
        glDepthFunc(GL_LESS);
        glDepthMask(GL_FALSE);
        drawParticlesAndTrails(cam, entities, &frustum, !skipPlanar);
    }

    // 7. Editor 3D Debug Geometry (grids, bounds, gizmos) — strictly skipped in probes/planar water.
    if (!skipPlanar && debugDraw && !debugDraw->empty()) {
        drawDebugGeometry(cam, *debugDraw, outputLinear);
    }

    if (useClipPlane)
        glDisable(ClipDistance0);

    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    gl.ActiveTexture(Texture0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (stats && !skipPlanar)
        stats->end();
}

void Renderer::drawGeometry(const Camera &cam, std::span<const RigidBody> bodies,
                            const Scene *entities, int depthMode, const LightBasis *cullBasis,
                            const Frustum *frustum, bool skipPlanar, bool forcePbr,
                            bool recordStats, const SkyProbe *activeLocalProbe, Vec3 localProbePos,
                            float localProbeRadius, float localProbeIntensity) {
    const bool depthPass = depthMode != 0;
    const GLint locOffset = depthPass ? depthLocs.offset : sceneLocs.offset;
    const GLint locCol0 = depthPass ? depthLocs.col0 : sceneLocs.col0;
    const GLint locCol1 = depthPass ? depthLocs.col1 : sceneLocs.col1;
    const GLint locCol2 = depthPass ? depthLocs.col2 : sceneLocs.col2;
    const GLint locInst = depthPass ? depthLocs.instanced : sceneLocs.instanced;
    const GLint locSkin = depthPass ? depthLocs.skinned : sceneLocs.skinned;

    auto visibleInShadow = [&](Vec3 relPos, double boundRadius) {
        if (!cullBasis)
            return true;
        if (cullBasis->range > 24. &&
            boundRadius < cullBasis->range * (1.5 / double(shadowMap.resolution())))
            return false;
        double pad = boundRadius / cullBasis->range;
        double lx = dot(relPos, cullBasis->x) + cullBasis->snap.x;
        double ly = dot(relPos, cullBasis->y) + cullBasis->snap.y;
        double lz = dot(relPos, cullBasis->z) + cullBasis->snap.z;
        return std::abs(lx) <= 1. + pad && std::abs(ly) <= 1. + pad && std::abs(lz) <= 1. + pad;
    };

    bool cullOn = true, frontCw = false;
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    auto setCullState = [&](bool doubleSided, bool flipped) {
        bool wantCull = !doubleSided;
        if (wantCull != cullOn) {
            if (wantCull)
                glEnable(GL_CULL_FACE);
            else
                glDisable(GL_CULL_FACE);
            cullOn = wantCull;
        }
        if (flipped != frontCw) {
            glFrontFace(flipped ? GL_CW : GL_CCW);
            frontCw = flipped;
        }
    };

    auto recordDraw = [&](const GpuMesh &m, unsigned instances) {
        if (!stats || !recordStats)
            return;
        ++stats->drawCalls;
        if (depthMode == 1)
            ++stats->shadowDrawCalls;
        else {
            stats->renderedInstances += instances;
            stats->renderedTriangles += m.triangleCount() * instances;
        }
    };

    GLuint boundTex2 = 0, boundTex3 = 0, boundTex8 = 0, boundTex9 = 0, boundTex10 = 0,
           boundTex11 = 0;
    bool matBound = false;
    BatchKey lastKey{};
    auto bindDepthAlpha = [&](const BatchKey &k) {
        const bool wantMask = k.alphaMode == AlphaMode::Mask && k.albedoTex != 0;
        gl.Uniform1i(depthLocs.alphaTest, wantMask ? 1 : 0);
        if (wantMask) {
            gl.Uniform1f(depthLocs.uvScale, k.uvScale);
            gl.Uniform1f(depthLocs.alphaCutoff, k.alphaCutoff);
            if (k.albedoTex != boundTex2) {
                gl.ActiveTexture(Texture0 + 2);
                glBindTexture(GL_TEXTURE_2D, k.albedoTex);
                boundTex2 = k.albedoTex;
            }
        }
    };
    auto bindMaterial = [&](const BatchKey &k) {
        if (depthPass) {
            bindDepthAlpha(k);
            return;
        }
        bool matChanged = !matBound || k.albedoTex != lastKey.albedoTex ||
                          k.roughTex != lastKey.roughTex || k.normalTex != lastKey.normalTex ||
                          k.heightTex != lastKey.heightTex || k.emissiveTex != lastKey.emissiveTex ||
                          k.aoTex != lastKey.aoTex || k.roughness != lastKey.roughness ||
                          k.metallic != lastKey.metallic || k.uvScale != lastKey.uvScale ||
                          k.normalStrength != lastKey.normalStrength ||
                          k.heightScale != lastKey.heightScale ||
                          k.aoStrength != lastKey.aoStrength || k.emissiveR != lastKey.emissiveR ||
                          k.emissiveG != lastKey.emissiveG || k.emissiveB != lastKey.emissiveB ||
                          k.opacity != lastKey.opacity || k.alphaCutoff != lastKey.alphaCutoff ||
                          k.alphaMode != lastKey.alphaMode || k.pbr != lastKey.pbr ||
                          k.triplanar != lastKey.triplanar || k.isWater != lastKey.isWater ||
                          k.packedMr != lastKey.packedMr;
        if (matChanged) {
            gl.Uniform1i(sceneLocs.pbrEnabled, k.pbr ? 1 : 0);
            gl.Uniform1f(sceneLocs.roughness, k.roughness);
            gl.Uniform1f(sceneLocs.metallic, k.metallic);
            gl.Uniform1f(sceneLocs.uvScale, k.uvScale);
            gl.Uniform1f(sceneLocs.normalStrength, k.normalStrength);
            gl.Uniform1f(sceneLocs.heightScale, k.heightScale);
            gl.Uniform1f(sceneLocs.aoStrength, k.aoStrength);
            gl.Uniform3f(sceneLocs.emissiveColor, k.emissiveR, k.emissiveG, k.emissiveB);
            gl.Uniform1f(sceneLocs.opacity, k.opacity);
            gl.Uniform1f(sceneLocs.alphaCutoff, k.alphaCutoff);
            gl.Uniform1i(sceneLocs.alphaMode, int(k.alphaMode));
            gl.Uniform1i(sceneLocs.useTriplanar, k.triplanar ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasAlbedoMap, k.albedoTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasRoughnessMap, k.roughTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasNormalMap, k.normalTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasHeightMap, k.heightTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasEmissiveMap, k.emissiveTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.hasAoMap, k.aoTex ? 1 : 0);
            gl.Uniform1i(sceneLocs.packedMr, k.packedMr ? 1 : 0);
            gl.Uniform1i(sceneLocs.planarWater,
                         (!skipPlanar && k.isWater && hasPlanarImage) ? 1 : 0);
            if (k.albedoTex && k.albedoTex != boundTex2) {
                gl.ActiveTexture(Texture0 + 2);
                glBindTexture(GL_TEXTURE_2D, k.albedoTex);
                boundTex2 = k.albedoTex;
            }
            if (k.roughTex && k.roughTex != boundTex3) {
                gl.ActiveTexture(Texture0 + 3);
                glBindTexture(GL_TEXTURE_2D, k.roughTex);
                boundTex3 = k.roughTex;
            }
            if (k.normalTex && k.normalTex != boundTex8) {
                gl.ActiveTexture(Texture0 + 8);
                glBindTexture(GL_TEXTURE_2D, k.normalTex);
                boundTex8 = k.normalTex;
            }
            if (k.heightTex && k.heightTex != boundTex9) {
                gl.ActiveTexture(Texture0 + 9);
                glBindTexture(GL_TEXTURE_2D, k.heightTex);
                boundTex9 = k.heightTex;
            }
            if (k.emissiveTex && k.emissiveTex != boundTex10) {
                gl.ActiveTexture(Texture0 + 10);
                glBindTexture(GL_TEXTURE_2D, k.emissiveTex);
                boundTex10 = k.emissiveTex;
            }
            if (k.aoTex && k.aoTex != boundTex11) {
                gl.ActiveTexture(Texture0 + 11);
                glBindTexture(GL_TEXTURE_2D, k.aoTex);
                boundTex11 = k.aoTex;
            }
            lastKey = k;
            matBound = true;
        }
        gl.Uniform1i(sceneLocs.hasUv, k.mesh->hasUvs() ? 1 : 0);
    };

    auto resetExtraMapFlags = [&]() {
        if (depthPass) {
            gl.Uniform1i(depthLocs.alphaTest, 0);
            return;
        }
        gl.Uniform1i(sceneLocs.hasNormalMap, 0);
        gl.Uniform1i(sceneLocs.hasHeightMap, 0);
        gl.Uniform1i(sceneLocs.hasEmissiveMap, 0);
        gl.Uniform1i(sceneLocs.hasAoMap, 0);
        gl.Uniform1i(sceneLocs.packedMr, 0);
        gl.Uniform1f(sceneLocs.normalStrength, 1.f);
        gl.Uniform1f(sceneLocs.heightScale, 0.f);
        gl.Uniform1f(sceneLocs.aoStrength, 1.f);
        gl.Uniform1f(sceneLocs.opacity, 1.f);
        gl.Uniform1f(sceneLocs.alphaCutoff, .5f);
        gl.Uniform1i(sceneLocs.alphaMode, 0);
        gl.Uniform3f(sceneLocs.emissiveColor, 1.f, 1.f, 1.f);
    };

    // 1. Streamed procedural terrain chunks.
    if (!tiles.empty()) {
        gl.Uniform1i(locInst, 0);
        gl.Uniform1i(locSkin, 0);
        gl.Uniform3f(locCol0, 1.f, 0.f, 0.f);
        gl.Uniform3f(locCol1, 0.f, 1.f, 0.f);
        gl.Uniform3f(locCol2, 0.f, 0.f, 1.f);
        resetExtraMapFlags();
        if (!depthPass) {
            gl.Uniform3f(sceneLocs.tint, 1.f, 1.f, 1.f);
            gl.Uniform1f(sceneLocs.emission, 0.f);
            gl.Uniform1f(sceneLocs.localProbeBlend, 0.f);
            gl.Uniform1i(sceneLocs.terrainMode, forcePbr ? 1 : 0);
            gl.Uniform1i(sceneLocs.pbrEnabled, forcePbr ? 1 : 0);
            gl.Uniform1i(sceneLocs.useTriplanar, 1);
            gl.Uniform1i(sceneLocs.hasAlbedoMap, 0);
            gl.Uniform1i(sceneLocs.hasRoughnessMap, 0);
            gl.Uniform1i(sceneLocs.hasUv, 0);
            gl.Uniform1i(sceneLocs.planarWater, 0);
            gl.Uniform1f(sceneLocs.roughness, .88f);
            gl.Uniform1f(sceneLocs.metallic, 0.f);
            gl.Uniform1f(sceneLocs.uvScale, .22f);
            if (forcePbr) {
                gl.ActiveTexture(Texture0 + 2);
                glBindTexture(GL_TEXTURE_2D, textures.get(ProceduralTexture::Grass, terrainSeed));
                gl.ActiveTexture(Texture0 + 3);
                glBindTexture(GL_TEXTURE_2D,
                              textures.get(ProceduralTexture::CliffRock, terrainSeed));
                gl.ActiveTexture(Texture0 + 4);
                glBindTexture(GL_TEXTURE_2D,
                              textures.get(ProceduralTexture::DirtRoad, terrainSeed));
                boundTex2 = boundTex3 = 0;
            }
        }
        visibleChunks.clear();
        const double chunkRadius = double(Side) * 1.3;
        const double chunkMinY = double(Bottom) - 2.,
                     chunkMaxY = double(Bottom + Levels * Step) + 12.;
        for (auto &[coord, mesh] : tiles) {
            Vec3 worldOrigin = origin(coord);
            Vec3 rel = worldOrigin - cam.position;
            if (cullBasis) {
                if (!visibleInShadow(rel + Vec3{Side * .5, 16, Side * .5}, chunkRadius))
                    continue;
            } else if (frustum) {
                Vec3 relMin{rel.x, chunkMinY - cam.position.y, rel.z};
                Vec3 relMax{rel.x + Side, chunkMaxY - cam.position.y, rel.z + Side};
                if (!frustum->containsBox(relMin, relMax)) {
                    if (stats && recordStats && !depthPass)
                        ++stats->culledChunks;
                    continue;
                }
            }
            Vec3 centerRel = rel + Vec3{Side * .5, 0, Side * .5};
            visibleChunks.push_back({dot(centerRel, centerRel), {coord, &mesh}});
        }
        if (!depthPass && visibleChunks.size() > 1) {
            std::sort(visibleChunks.begin(), visibleChunks.end(),
                      [](const auto &a, const auto &b) { return a.first < b.first; });
        }
        setCullState(false, false);
        for (const auto &[_, entry] : visibleChunks) {
            Vec3 worldOrigin = origin(entry.first);
            Vec3 rel = worldOrigin - cam.position;
            gl.Uniform3f(locOffset, float(rel.x), float(rel.y), float(rel.z));
            if (!depthPass) {
                Vec3 mod = wrapOrigin(worldOrigin);
                gl.Uniform3f(sceneLocs.worldOriginMod, float(mod.x), float(mod.y), float(mod.z));
            }
            entry.second->draw();
            recordDraw(*entry.second, 1);
        }
    }

    // 2. Standalone RigidBody debug shapes.
    if (bodies.size() > 1) {
        gl.Uniform1i(locInst, 0);
        gl.Uniform1i(locSkin, 0);
        resetExtraMapFlags();
        if (!depthPass) {
            gl.Uniform3f(sceneLocs.tint, 1.f, 1.f, 1.f);
            gl.Uniform1f(sceneLocs.emission, 0.f);
            gl.Uniform1f(sceneLocs.localProbeBlend, 0.f);
            gl.Uniform1i(sceneLocs.terrainMode, 0);
            gl.Uniform1i(sceneLocs.pbrEnabled, forcePbr ? 1 : 0);
            gl.Uniform1i(sceneLocs.useTriplanar, 0);
            gl.Uniform1i(sceneLocs.hasAlbedoMap, 0);
            gl.Uniform1i(sceneLocs.hasRoughnessMap, 0);
            gl.Uniform1i(sceneLocs.hasUv, 0);
            gl.Uniform1i(sceneLocs.planarWater, 0);
            gl.Uniform1f(sceneLocs.roughness, .75f);
            gl.Uniform1f(sceneLocs.metallic, 0.f);
        }
        setCullState(false, false);
        for (size_t i = 1; i < bodies.size(); ++i) {
            const auto &b = bodies[i];
            Vec3 rel = b.position - cam.position;
            auto ext = b.extent();
            double r = length(ext);
            if (cullBasis && !visibleInShadow(rel, r))
                continue;
            if (frustum && !frustum->containsSphere(rel, r))
                continue;
            gl.Uniform3f(locOffset, float(rel.x), float(rel.y), float(rel.z));
            gl.Uniform3f(locCol0, float(ext.x), 0.f, 0.f);
            gl.Uniform3f(locCol1, 0.f, float(ext.y), 0.f);
            gl.Uniform3f(locCol2, 0.f, 0.f, float(ext.z));
            if (!depthPass) {
                Vec3 mod = wrapOrigin(b.position);
                gl.Uniform3f(sceneLocs.worldOriginMod, float(mod.x), float(mod.y), float(mod.z));
            }
            auto &mesh = b.shape == Shape::Box ? box : sphere;
            mesh.draw();
            recordDraw(mesh, 1);
        }
    }

    if (!entities)
        return;

    // 2.5 Authored Blank-Canvas Heightfield Terrains (4-layer PBR splatmap + dirty 32x32 patches)
    {
        for (auto it = terrainGpus.begin(); it != terrainGpus.end();) {
            Entity te = entities->find(it->first);
            const auto *ttc = te ? te.tryGet<TerrainComponent>() : nullptr;
            if (!te || !te.active() || !ttc || !ttc->asset || !ttc->asset->valid()) {
                if (it->second.splatTex)
                    glDeleteTextures(1, &it->second.splatTex);
                it = terrainGpus.erase(it);
            } else {
                ++it;
            }
        }

        auto resolveLayerTex = [&](const TerrainLayer &ly) -> GLuint {
            if (ly.customAlbedo && ly.customAlbedo->valid())
                return textures.get(ly.customAlbedo);
            if (ly.texture != ProceduralTexture::None)
                return textures.get(ly.texture, terrainSeed);
            return textures.whiteTexture();
        };

        auto smoothVertexNormal = [](const TerrainAsset &ta, int vx, int vz) -> Vec3 {
            float hL = ta.heightAt(vx - 1, vz);
            float hR = ta.heightAt(vx + 1, vz);
            float hD = ta.heightAt(vx, vz - 1);
            float hU = ta.heightAt(vx, vz + 1);
            double step = double(ta.cellSize) * 2.0;
            return unit(Vec3{double(hL - hR), step, double(hD - hU)}, {0, 1, 0});
        };

        for (const auto &ep : entities->entities()) {
            const auto *tcPtr = ep.tryGet<TerrainComponent>();
            if (!ep.active() || !tcPtr || !tcPtr->visible || !tcPtr->asset ||
                !tcPtr->asset->valid())
                continue;
            const auto &tc = *tcPtr;
            if (depthMode == 1 && !tc.castsShadow)
                continue;
            const auto &ta = *tc.asset;
            auto &tg = terrainGpus[ep.id()];

            if (tg.layoutVersion != ta.layoutVersion || tg.patches.size() != ta.patches.size()) {
                tg.patches.clear();
                tg.patches.resize(ta.patches.size());
                tg.layoutVersion = ta.layoutVersion;
            }

            // Upload / sub-update live RGBA8 splatmap texture
            if (!tg.splatTex) {
                glGenTextures(1, &tg.splatTex);
                glBindTexture(GL_TEXTURE_2D, tg.splatTex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);
                tg.splatW = 0;
                tg.splatH = 0;
                tg.splatVersion = 0;
            }
            if (tg.splatW != ta.width || tg.splatH != ta.height ||
                tg.splatVersion != ta.splatVersion) {
                glBindTexture(GL_TEXTURE_2D, tg.splatTex);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                if (tg.splatW != ta.width || tg.splatH != ta.height) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ta.width, ta.height, 0, GL_RGBA,
                                 GL_UNSIGNED_BYTE, ta.splats.data());
                    tg.splatW = ta.width;
                    tg.splatH = ta.height;
                } else {
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ta.width, ta.height, GL_RGBA,
                                    GL_UNSIGNED_BYTE, ta.splats.data());
                }
                tg.splatVersion = ta.splatVersion;
            }

            // Rebuild only dirty 32x32 patches
            const double invW = 1.0 / double(std::max(1, ta.width - 1));
            const double invH = 1.0 / double(std::max(1, ta.height - 1));
            for (std::size_t patchIdx = 0; patchIdx < ta.patches.size(); ++patchIdx) {
                const auto &p = ta.patches[patchIdx];
                auto &gp = tg.patches[patchIdx];
                if (!gp.mesh)
                    gp.mesh = std::make_unique<GpuMesh>(gl);
                if (gp.version == p.version)
                    continue;
                Mesh patchMesh;
                std::vector<float> patchUvs;
                const std::size_t maxVerts =
                    std::size_t(p.x1 - p.x0) * std::size_t(p.z1 - p.z0) * 6u;
                patchMesh.reserve(maxVerts);
                patchUvs.reserve(maxVerts * 2u);

                auto emitVert = [&](int vx, int vz) {
                    Vec3 pos = ta.gridToLocal(vx, vz);
                    Vec3 nrm = smoothVertexNormal(ta, vx, vz);
                    auto sp = ta.splatAt(vx, vz);
                    float wSum = std::max(1.f, float(sp[0]) + float(sp[1]) + float(sp[2]) + float(sp[3]));
                    Vec3 tint = (ta.layers[0].tint * (float(sp[0]) / wSum)) +
                                (ta.layers[1].tint * (float(sp[1]) / wSum)) +
                                (ta.layers[2].tint * (float(sp[2]) / wSum)) +
                                (ta.layers[3].tint * (float(sp[3]) / wSum));
                    patchMesh.push_back({float(pos.x), float(pos.y), float(pos.z), float(nrm.x),
                                         float(nrm.y), float(nrm.z), float(tint.x), float(tint.y),
                                         float(tint.z)});
                    patchUvs.push_back(float(double(vx) * invW));
                    patchUvs.push_back(float(double(vz) * invH));
                };

                for (int cz = p.z0; cz < p.z1; ++cz) {
                    for (int cx = p.x0; cx < p.x1; ++cx) {
                        if (ta.isCellHole(cx, cz))
                            continue;
                        // CCW winding when viewed from +Y
                        emitVert(cx, cz);
                        emitVert(cx, cz + 1);
                        emitVert(cx + 1, cz + 1);

                        emitVert(cx, cz);
                        emitVert(cx + 1, cz + 1);
                        emitVert(cx + 1, cz);
                    }
                }
                gp.mesh->upload(patchMesh, patchUvs, DynamicDraw);
                gp.version = p.version;
            }

            // Bind shader state & draw frustum-visible patches
            WorldTransform wt = entities->worldTransform(ep, false);
            Vec3 rel = wt.position - cam.position;
            gl.Uniform1i(locInst, 0);
            gl.Uniform1i(locSkin, 0);
            gl.Uniform3f(locOffset, float(rel.x), float(rel.y), float(rel.z));
            gl.Uniform3f(locCol0, 1.f, 0.f, 0.f);
            gl.Uniform3f(locCol1, 0.f, 1.f, 0.f);
            gl.Uniform3f(locCol2, 0.f, 0.f, 1.f);
            if (!depthPass) {
                resetExtraMapFlags();
                Vec3 mod = wrapOrigin(wt.position);
                gl.Uniform3f(sceneLocs.worldOriginMod, float(mod.x), float(mod.y), float(mod.z));
                gl.Uniform3f(sceneLocs.tint, 1.f, 1.f, 1.f);
                gl.Uniform1f(sceneLocs.emission, 0.f);
                gl.Uniform1f(sceneLocs.localProbeBlend, 0.f);
                gl.Uniform1i(sceneLocs.pbrEnabled, forcePbr ? 1 : 0);
                gl.Uniform1i(sceneLocs.terrainMode, forcePbr ? 2 : 0);
                gl.Uniform1i(sceneLocs.useTriplanar, 0);
                gl.Uniform1i(sceneLocs.hasAlbedoMap, 0);
                gl.Uniform1i(sceneLocs.hasRoughnessMap, 0);
                gl.Uniform1i(sceneLocs.hasUv, 1);
                gl.Uniform1i(sceneLocs.planarWater, 0);
                gl.Uniform1f(sceneLocs.roughness, ta.layers[0].roughness);
                gl.Uniform1f(sceneLocs.metallic, ta.layers[0].metallic);
                gl.Uniform1f(sceneLocs.uvScale, ta.layers[0].uvScale);
                if (forcePbr) {
                    gl.ActiveTexture(Texture0 + 2);
                    glBindTexture(GL_TEXTURE_2D, resolveLayerTex(ta.layers[0]));
                    gl.ActiveTexture(Texture0 + 4);
                    glBindTexture(GL_TEXTURE_2D, resolveLayerTex(ta.layers[1]));
                    gl.ActiveTexture(Texture0 + 3);
                    glBindTexture(GL_TEXTURE_2D, resolveLayerTex(ta.layers[2]));
                    gl.ActiveTexture(Texture0 + 10);
                    glBindTexture(GL_TEXTURE_2D, resolveLayerTex(ta.layers[3]));
                    gl.ActiveTexture(Texture0 + 11);
                    glBindTexture(GL_TEXTURE_2D, tg.splatTex);
                    boundTex2 = boundTex3 = 0;
                }
            }
            setCullState(false, false);

            const double hw = double(ta.halfWidth());
            const double hd = double(ta.halfDepth());
            const double cs = double(ta.cellSize);
            for (std::size_t patchIdx = 0; patchIdx < ta.patches.size(); ++patchIdx) {
                const auto &p = ta.patches[patchIdx];
                const auto &gp = tg.patches[patchIdx];
                if (!gp.mesh || gp.mesh->triangleCount() == 0)
                    continue;
                Vec3 lo{rel.x + double(p.x0) * cs - hw, rel.y + double(p.minY) - 0.1,
                        rel.z + double(p.z0) * cs - hd};
                Vec3 hi{rel.x + double(p.x1) * cs - hw, rel.y + double(p.maxY) + 0.1,
                        rel.z + double(p.z1) * cs - hd};
                if (cullBasis) {
                    Vec3 mid = (lo + hi) * 0.5f;
                    double rad = length((hi - lo) * 0.5f);
                    if (!visibleInShadow(mid, rad))
                        continue;
                } else if (frustum) {
                    if (!frustum->containsBox(lo, hi)) {
                        if (stats && recordStats && !depthPass)
                            ++stats->culledChunks;
                        continue;
                    }
                }
                gp.mesh->draw();
                recordDraw(*gp.mesh, 1);
            }
        }
    }

    auto computeProbeBlend = [&](Vec3 worldPos) -> float {
        if (!activeLocalProbe || localProbeRadius <= 0.f)
            return 0.f;
        double d = length(worldPos - localProbePos);
        return std::clamp(
            float(smooth(double(localProbeRadius), double(localProbeRadius) * .35, d)) *
                localProbeIntensity,
            0.f, 1.f);
    };

    visibleIndices.clear();
    visibleIndices.reserve(frameItems.size());
    for (std::size_t i = 0; i < frameItems.size(); ++i) {
        const auto &item = frameItems[i];
        if (depthMode == 1 && !item.castsShadow)
            continue;
        if (skipPlanar && item.key.isWater)
            continue;
        Vec3 rel = item.world.position - cam.position;
        if (depthMode == 1) {
            if (item.shadowMaxDist > 0.f &&
                item.distSq > double(item.shadowMaxDist) * item.shadowMaxDist)
                continue;
            if (!visibleInShadow(rel, item.boundRadius))
                continue;
        } else {
            if (item.maxDrawDist > 0.f &&
                item.distSq > double(item.maxDrawDist) * item.maxDrawDist) {
                if (stats && recordStats && !depthPass)
                    ++stats->culledEntities;
                continue;
            }
            if (frustum && !frustum->containsSphere(rel, item.boundRadius)) {
                if (stats && recordStats && !depthPass)
                    ++stats->culledEntities;
                continue;
            }
        }
        visibleIndices.push_back(i);
    }

    std::sort(visibleIndices.begin(), visibleIndices.end(), [&](std::size_t a, std::size_t b) {
        const auto &ia = frameItems[a], &ib = frameItems[b];
        if (depthPass) {
            bool ma = ia.key.alphaMode == AlphaMode::Mask;
            bool mb = ib.key.alphaMode == AlphaMode::Mask;
            GLuint texA = ma ? ia.key.albedoTex : 0;
            GLuint texB = mb ? ib.key.albedoTex : 0;
            auto ta = std::tie(ia.key.mesh, ia.key.doubleSided, ia.key.flipped, ma, texA);
            auto tb = std::tie(ib.key.mesh, ib.key.doubleSided, ib.key.flipped, mb, texB);
            if (ta != tb)
                return ta < tb;
            return ia.distSq < ib.distSq;
        }
        if (ia.key != ib.key)
            return ia.key < ib.key;
        return ia.distSq < ib.distSq;
    });

    instanceScratch.clear();
    batchScratch.clear();

    auto appendInstance = [&](const WorldTransform &wt, Vec3 tint, float emission) {
        Vec3 rel = wt.position - cam.position;
        Vec3 mod = depthPass ? Vec3{} : wrapOrigin(wt.position);
        float pb = depthPass ? 0.f : computeProbeBlend(wt.position);
        InstanceGpu gpu{};
        writeVec4(gpu.col0, wt.col0, float(rel.x));
        writeVec4(gpu.col1, wt.col1, float(rel.y));
        writeVec4(gpu.col2, wt.col2, float(rel.z));
        writeVec4(gpu.tintEm, tint, emission);
        writeVec4(gpu.originProbe, mod, pb);
        instanceScratch.push_back(gpu);
    };

    for (std::size_t idx = 0; idx < visibleIndices.size();) {
        const auto &first = frameItems[visibleIndices[idx]];
        std::size_t batchStart = instanceScratch.size();
        double minDistSq = first.distSq;
        std::size_t j = idx;
        while (j < visibleIndices.size()) {
            const auto &cur = frameItems[visibleIndices[j]];
            bool same = depthPass
                            ? (cur.key.mesh == first.key.mesh &&
                               cur.key.doubleSided == first.key.doubleSided &&
                               cur.key.flipped == first.key.flipped &&
                               cur.key.alphaMode == first.key.alphaMode &&
                               (cur.key.alphaMode != AlphaMode::Mask ||
                                (cur.key.albedoTex == first.key.albedoTex &&
                                 cur.key.uvScale == first.key.uvScale &&
                                 cur.key.alphaCutoff == first.key.alphaCutoff)))
                            : (cur.key == first.key);
            if (!same)
                break;
            appendInstance(cur.world, cur.tint, cur.emission);
            minDistSq = std::min(minDistSq, cur.distSq);
            ++j;
        }
        batchScratch.push_back(
            {first.key, batchStart, instanceScratch.size() - batchStart, minDistSq});
        idx = j;
    }

    // Explicit InstancedMeshComponent batches with 64-instance cluster culling.
    for (auto &[id, cache] : instancedCaches) {
        Entity e = entities->find(id);
        const auto *imPtr = e ? e.tryGet<InstancedMeshComponent>() : nullptr;
        if (!imPtr || !imPtr->visible || !imPtr->asset)
            continue;
        const auto &im = *imPtr;
        if (depthMode == 1 && !im.castsShadow)
            continue;
        const MaterialAsset *mat = im.material.get();
        bool isWater = mat && mat->planarReflection;
        if (skipPlanar && isWater)
            continue;
        GpuMesh &gpu = ensureAsset(im.asset, im.uvs);
        double maxDistSq =
            (depthMode == 1 ? double(im.shadowMaxDistance) : double(im.maxDrawDistance));
        maxDistSq *= maxDistSq;

        const bool splitWinding = !im.doubleSided && !(mat && mat->doubleSided);
        bool sawFlipped = false;
        for (int passFlip = 0; passFlip < (splitWinding ? 2 : 1); ++passFlip) {
            if (passFlip == 1 && !sawFlipped)
                break;
            const bool wantFlip = (passFlip == 1);
            BatchKey key = buildBatchKey(gpu, mat, forcePbr, im.doubleSided, wantFlip, depthPass);
            std::size_t batchStart = instanceScratch.size();
            double minDistSq = 1e18;
            for (const auto &cluster : cache.clusters) {
                Vec3 cRel = cluster.center - cam.position;
                if (depthMode == 1) {
                    if (!visibleInShadow(cRel, cluster.radius))
                        continue;
                } else if (frustum && !frustum->containsSphere(cRel, cluster.radius)) {
                    if (passFlip == 0 && stats && recordStats && !depthPass)
                        stats->culledEntities += unsigned(cluster.count);
                    continue;
                }
                for (std::size_t k = cluster.start; k < cluster.start + cluster.count; ++k) {
                    const auto &inst = cache.items[k];
                    if (splitWinding) {
                        if (inst.flipped)
                            sawFlipped = true;
                        if (inst.flipped != wantFlip)
                            continue;
                    }
                    Vec3 rel = inst.world.position - cam.position;
                    double d2 = dot(rel, rel);
                    if (maxDistSq > 0. && d2 > maxDistSq) {
                        if (passFlip == 0 && stats && recordStats && !depthPass)
                            ++stats->culledEntities;
                        continue;
                    }
                    if (depthMode == 1) {
                        if (!visibleInShadow(rel, inst.boundRadius))
                            continue;
                    } else if (frustum && !frustum->containsSphere(rel, inst.boundRadius)) {
                        if (passFlip == 0 && stats && recordStats && !depthPass)
                            ++stats->culledEntities;
                        continue;
                    }
                    appendInstance(inst.world, inst.tint, inst.emission);
                    minDistSq = std::min(minDistSq, d2);
                }
            }
            if (instanceScratch.size() > batchStart)
                batchScratch.push_back(
                    {key, batchStart, instanceScratch.size() - batchStart, minDistSq});
        }
    }

    if (!depthPass)
        gl.Uniform1i(sceneLocs.terrainMode, 0);

    if (!batchScratch.empty()) {
        if (!depthPass && batchScratch.size() > 1) {
            std::sort(batchScratch.begin(), batchScratch.end(),
                      [](const DrawBatch &a, const DrawBatch &b) {
                          return a.minDistSq < b.minDistSq;
                      });
        }
        uploadInstances(instanceScratch);
        gl.Uniform1i(locInst, 1);
        gl.Uniform1i(locSkin, 0);

        for (const auto &batch : batchScratch) {
            setCullState(batch.key.doubleSided, batch.key.flipped);
            bindMaterial(batch.key);
            batch.key.mesh->bindInstanceRange(instanceVbo, batch.start * sizeof(InstanceGpu),
                                              sizeof(InstanceGpu));
            batch.key.mesh->drawInstanced(GLsizei(batch.count));
            recordDraw(*batch.key.mesh, unsigned(batch.count));
            if (stats && recordStats && !depthPass)
                ++stats->instancedBatches;
        }
    }

    // 4. GPU-skinned meshes (shadow pass, depth pre-pass, and main PBR pass).
    if (!skinnedItems.empty()) {
        gl.Uniform1i(locInst, 0);
        gl.Uniform1i(locSkin, 1);
        for (const auto &sk : skinnedItems) {
            const auto &item = sk.item;
            if (depthMode == 1 && !item.castsShadow)
                continue;
            if (skipPlanar && item.key.isWater)
                continue;
            Vec3 rel = item.world.position - cam.position;
            if (depthMode == 1) {
                if (item.shadowMaxDist > 0.f &&
                    item.distSq > double(item.shadowMaxDist) * item.shadowMaxDist)
                    continue;
                if (!visibleInShadow(rel, item.boundRadius))
                    continue;
            } else {
                if (item.maxDrawDist > 0.f &&
                    item.distSq > double(item.maxDrawDist) * item.maxDrawDist) {
                    if (stats && recordStats && !depthPass)
                        ++stats->culledEntities;
                    continue;
                }
                if (frustum && !frustum->containsSphere(rel, item.boundRadius)) {
                    if (stats && recordStats && !depthPass)
                        ++stats->culledEntities;
                    continue;
                }
            }
            if (!sk.boneFloats.empty()) {
                gl.BindBuffer(UniformBuffer, boneUbo);
                gl.BufferSubData(UniformBuffer, 0,
                                 std::ptrdiff_t(sk.boneFloats.size() * sizeof(float)),
                                 sk.boneFloats.data());
            }
            setCullState(item.key.doubleSided, item.key.flipped);
            bindMaterial(item.key);
            gl.Uniform3f(locOffset, float(rel.x), float(rel.y), float(rel.z));
            gl.Uniform3f(locCol0, float(item.world.col0.x), float(item.world.col0.y),
                         float(item.world.col0.z));
            gl.Uniform3f(locCol1, float(item.world.col1.x), float(item.world.col1.y),
                         float(item.world.col1.z));
            gl.Uniform3f(locCol2, float(item.world.col2.x), float(item.world.col2.y),
                         float(item.world.col2.z));
            if (!depthPass) {
                Vec3 mod = wrapOrigin(item.world.position);
                gl.Uniform3f(sceneLocs.worldOriginMod, float(mod.x), float(mod.y), float(mod.z));
                gl.Uniform3f(sceneLocs.tint, float(item.tint.x), float(item.tint.y),
                             float(item.tint.z));
                gl.Uniform1f(sceneLocs.emission, item.emission);
                gl.Uniform1f(sceneLocs.localProbeBlend, computeProbeBlend(item.world.position));
            }
            item.key.mesh->draw();
            recordDraw(*item.key.mesh, 1);
        }
        gl.Uniform1i(locSkin, 0);
    }
}

void Renderer::drawTranslucent(const Camera &cam, const Frustum *frustum, bool skipPlanar,
                               bool recordStats, const SkyProbe *activeLocalProbe,
                               Vec3 localProbePos, float localProbeRadius,
                               float localProbeIntensity) {
    struct TransRef {
        const ExtractedItem *item = nullptr;
        const std::vector<float> *bones = nullptr;
        double distSq = 0;
    };
    std::vector<TransRef> list;
    list.reserve(translucentItems.size() + translucentSkinnedItems.size());

    auto consider = [&](const ExtractedItem &it, const std::vector<float> *bones) {
        if (skipPlanar && it.key.isWater)
            return;
        Vec3 rel = it.world.position - cam.position;
        double d2 = dot(rel, rel);
        if (it.maxDrawDist > 0.f && d2 > double(it.maxDrawDist) * it.maxDrawDist)
            return;
        if (frustum && !frustum->containsSphere(rel, it.boundRadius))
            return;
        list.push_back({&it, bones, d2});
    };
    for (const auto &it : translucentItems)
        consider(it, nullptr);
    for (const auto &sk : translucentSkinnedItems)
        consider(sk.item, &sk.boneFloats);
    if (list.empty())
        return;

    // Sort strictly back-to-front so overlapping stained glass and holograms blend cleanly.
    std::sort(list.begin(), list.end(),
              [](const TransRef &a, const TransRef &b) { return a.distSq > b.distSq; });

    auto computeProbeBlend = [&](Vec3 worldPos) -> float {
        if (!activeLocalProbe || localProbeRadius <= 0.f)
            return 0.f;
        double d = length(worldPos - localProbePos);
        return std::clamp(
            float(smooth(double(localProbeRadius), double(localProbeRadius) * .35, d)) *
                localProbeIntensity,
            0.f, 1.f);
    };

    gl.Uniform1i(sceneLocs.instanced, 0);
    BlendStyle activeBlend = BlendStyle::Alpha;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (const auto &ref : list) {
        const auto &item = *ref.item;
        const auto &k = item.key;
        if (k.blendStyle != activeBlend) {
            activeBlend = k.blendStyle;
            glBlendFunc(GL_SRC_ALPHA,
                        activeBlend == BlendStyle::Additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        }
        if (k.doubleSided)
            glDisable(GL_CULL_FACE);
        else
            glEnable(GL_CULL_FACE);
        glFrontFace(k.flipped ? GL_CW : GL_CCW);

        if (ref.bones && !ref.bones->empty()) {
            gl.Uniform1i(sceneLocs.skinned, 1);
            gl.BindBuffer(UniformBuffer, boneUbo);
            gl.BufferSubData(UniformBuffer, 0, std::ptrdiff_t(ref.bones->size() * sizeof(float)),
                             ref.bones->data());
        } else {
            gl.Uniform1i(sceneLocs.skinned, 0);
        }

        gl.Uniform1i(sceneLocs.pbrEnabled, k.pbr ? 1 : 0);
        gl.Uniform1f(sceneLocs.roughness, k.roughness);
        gl.Uniform1f(sceneLocs.metallic, k.metallic);
        gl.Uniform1f(sceneLocs.uvScale, k.uvScale);
        gl.Uniform1f(sceneLocs.normalStrength, k.normalStrength);
        gl.Uniform1f(sceneLocs.heightScale, k.heightScale);
        gl.Uniform1f(sceneLocs.aoStrength, k.aoStrength);
        gl.Uniform3f(sceneLocs.emissiveColor, k.emissiveR, k.emissiveG, k.emissiveB);
        gl.Uniform1f(sceneLocs.opacity, k.opacity);
        gl.Uniform1f(sceneLocs.alphaCutoff, k.alphaCutoff);
        gl.Uniform1i(sceneLocs.alphaMode, int(k.alphaMode));
        gl.Uniform1i(sceneLocs.useTriplanar, k.triplanar ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasAlbedoMap, k.albedoTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasRoughnessMap, k.roughTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasNormalMap, k.normalTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasHeightMap, k.heightTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasEmissiveMap, k.emissiveTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.hasAoMap, k.aoTex ? 1 : 0);
        gl.Uniform1i(sceneLocs.packedMr, k.packedMr ? 1 : 0);
        gl.Uniform1i(sceneLocs.planarWater, 0);
        gl.Uniform1i(sceneLocs.hasUv, k.mesh->hasUvs() ? 1 : 0);

        if (k.albedoTex) {
            gl.ActiveTexture(Texture0 + 2);
            glBindTexture(GL_TEXTURE_2D, k.albedoTex);
        }
        if (k.roughTex) {
            gl.ActiveTexture(Texture0 + 3);
            glBindTexture(GL_TEXTURE_2D, k.roughTex);
        }
        if (k.normalTex) {
            gl.ActiveTexture(Texture0 + 8);
            glBindTexture(GL_TEXTURE_2D, k.normalTex);
        }
        if (k.heightTex) {
            gl.ActiveTexture(Texture0 + 9);
            glBindTexture(GL_TEXTURE_2D, k.heightTex);
        }
        if (k.emissiveTex) {
            gl.ActiveTexture(Texture0 + 10);
            glBindTexture(GL_TEXTURE_2D, k.emissiveTex);
        }
        if (k.aoTex) {
            gl.ActiveTexture(Texture0 + 11);
            glBindTexture(GL_TEXTURE_2D, k.aoTex);
        }

        Vec3 rel = item.world.position - cam.position;
        Vec3 mod = wrapOrigin(item.world.position);
        gl.Uniform3f(sceneLocs.offset, float(rel.x), float(rel.y), float(rel.z));
        gl.Uniform3f(sceneLocs.col0, float(item.world.col0.x), float(item.world.col0.y),
                     float(item.world.col0.z));
        gl.Uniform3f(sceneLocs.col1, float(item.world.col1.x), float(item.world.col1.y),
                     float(item.world.col1.z));
        gl.Uniform3f(sceneLocs.col2, float(item.world.col2.x), float(item.world.col2.y),
                     float(item.world.col2.z));
        gl.Uniform3f(sceneLocs.worldOriginMod, float(mod.x), float(mod.y), float(mod.z));
        gl.Uniform3f(sceneLocs.tint, float(item.tint.x), float(item.tint.y), float(item.tint.z));
        gl.Uniform1f(sceneLocs.emission, item.emission);
        gl.Uniform1f(sceneLocs.localProbeBlend, computeProbeBlend(item.world.position));
        k.mesh->draw();
        if (stats && recordStats) {
            ++stats->drawCalls;
            ++stats->renderedInstances;
            stats->renderedTriangles += k.mesh->triangleCount();
        }
    }
    gl.Uniform1i(sceneLocs.skinned, 0);
}

void Renderer::drawParticlesAndTrails(const Camera &cam, const Scene *entities,
                                      const Frustum *frustum, bool recordStats) {
    // 1. Collect all live particles across every active ParticleEmitterComponent.
    particleScratch.clear();
    const bool interp = entities->interpolateTransforms;
    for (const auto &e : entities->entities()) {
        const auto *emPtr = e.tryGet<ParticleEmitterComponent>();
        if (!e.active() || !emPtr || emPtr->live.empty())
            continue;
        const auto &em = *emPtr;
        GLuint spriteTex = em.customSprite ? textures.get(em.customSprite)
                                           : textures.getParticleSprite(em.sprite);
        WorldTransform wt = em.worldSpace ? WorldTransform{} : entities->worldTransform(e, interp);
        Vec3 cStartLin = srgbVecToLinear(em.colorStart);
        Vec3 cEndLin = srgbVecToLinear(em.colorEnd);

        for (const auto &pt : em.live) {
            Vec3 worldPos = em.worldSpace ? pt.position : wt.transformPoint(pt.position);
            Vec3 rel = worldPos - cam.position;
            float t = std::clamp(pt.age / std::max(pt.lifetime, 1e-4f), 0.f, 1.f);
            float sz = (em.sizeStart + (em.sizeEnd - em.sizeStart) * t) * pt.sizeScale;
            if (sz <= 1e-4f)
                continue;
            if (frustum && !frustum->containsSphere(rel, double(sz) * 2.5))
                continue;
            float alpha = em.opacityStart + (em.opacityEnd - em.opacityStart) * t;
            // Smooth ramp-in on spawn (starts at 30% so instant bursts are visible on frame 0)
            alpha *= 0.30f + 0.70f * std::min(1.f, t * 12.f);
            if (alpha <= 0.004f)
                continue;
            float hdrEm = em.emissionStart + (em.emissionEnd - em.emissionStart) * t;
            Vec3 col = (cStartLin * float(1.f - t) + cEndLin * t) * hdrEm;

            ParticleGpu gpu{};
            gpu.posSize[0] = float(rel.x);
            gpu.posSize[1] = float(rel.y);
            gpu.posSize[2] = float(rel.z);
            gpu.posSize[3] = sz;
            gpu.colorAlpha[0] = float(col.x);
            gpu.colorAlpha[1] = float(col.y);
            gpu.colorAlpha[2] = float(col.z);
            gpu.colorAlpha[3] = alpha;
            if (em.stretchWithVelocity) {
                gpu.velRot[0] = float(pt.velocity.x);
                gpu.velRot[1] = float(pt.velocity.y);
                gpu.velRot[2] = float(pt.velocity.z);
                gpu.velRot[3] = -std::max(0.01f, em.stretchFactor);
            } else {
                gpu.velRot[0] = gpu.velRot[1] = gpu.velRot[2] = 0.f;
                gpu.velRot[3] = pt.rotation;
            }
            particleScratch.push_back({spriteTex, em.blend, dot(rel, rel), gpu});
        }
    }

    if (!particleScratch.empty()) {
        // Group Alpha particles first (back-to-front per sprite), then Additive particles (1 batch/sprite).
        std::sort(particleScratch.begin(), particleScratch.end(),
                  [](const ParticleBatchItem &a, const ParticleBatchItem &b) {
                      if (a.blend != b.blend)
                          return int(a.blend) < int(b.blend);
                      if (a.spriteTex != b.spriteTex)
                          return a.spriteTex < b.spriteTex;
                      return a.blend == BlendStyle::Alpha ? (a.distSq > b.distSq) : false;
                  });

        particleUpload.resize(particleScratch.size());
        for (std::size_t i = 0; i < particleScratch.size(); ++i)
            particleUpload[i] = particleScratch[i].gpu;
        uploadParticles(particleUpload);

        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        particleProg.use();
        gl.BindVertexArray(particleQuadVao);
        gl.BindBuffer(ArrayBuffer, particleInstanceVbo);

        for (std::size_t i = 0; i < particleScratch.size();) {
            std::size_t j = i + 1;
            while (j < particleScratch.size() &&
                   particleScratch[j].blend == particleScratch[i].blend &&
                   particleScratch[j].spriteTex == particleScratch[i].spriteTex)
                ++j;
            const std::size_t count = j - i;
            const bool add = particleScratch[i].blend == BlendStyle::Additive;
            glBlendFunc(GL_SRC_ALPHA, add ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            gl.Uniform1i(particleLocs.isAdditive, add ? 1 : 0);
            gl.ActiveTexture(Texture0 + 2);
            glBindTexture(GL_TEXTURE_2D, particleScratch[i].spriteTex);
            for (unsigned a = 0; a < 3; ++a) {
                gl.VertexAttribPointer(
                    1 + a, 4, GL_FLOAT, GL_FALSE, sizeof(ParticleGpu),
                    reinterpret_cast<const void *>(i * sizeof(ParticleGpu) +
                                                   std::size_t(a) * 4 * sizeof(float)));
            }
            gl.DrawArraysInstanced(GL_TRIANGLES, 0, 6, GLsizei(count));
            if (stats && recordStats) {
                ++stats->drawCalls;
                ++stats->instancedBatches;
                stats->renderedInstances += unsigned(count);
                stats->renderedTriangles += unsigned(count) * 2;
            }
            i = j;
        }
        gl.BindVertexArray(0);
    }

    // 2. Render camera-facing 3D Ribbon Trails.
    bool trailShaderActive = false;
    for (const auto &e : entities->entities()) {
        const auto *trPtr = e.tryGet<TrailComponent>();
        if (!e.active() || !trPtr || trPtr->points.size() < 2)
            continue;
        const auto &tr = *trPtr;
        const std::size_t n = tr.points.size();
        trailVertScratch.clear();
        trailVertScratch.reserve((n - 1) * 6);

        Vec3 cStartLin = srgbVecToLinear(tr.colorStart) * tr.emission;
        Vec3 cEndLin = srgbVecToLinear(tr.colorEnd) * tr.emission;

        auto makeEdge = [&](std::size_t idx, Vec3 &leftRel, Vec3 &rightRel, float &u, float &alpha,
                            Vec3 &col) {
            Vec3 cur = tr.points[idx].position;
            Vec3 prev = idx > 0 ? tr.points[idx - 1].position : cur;
            Vec3 next = (idx + 1 < n) ? tr.points[idx + 1].position : cur;
            Vec3 tang = unit(prev - next, {0, 1, 0});
            Vec3 viewDir = unit(cam.position - cur, {0, 0, 1});
            Vec3 side = unit(cross(tang, viewDir), {1, 0, 0});
            u = std::clamp(tr.points[idx].age / std::max(tr.lifetime, 1e-4f), 0.f, 1.f);
            float halfW = (tr.widthStart + (tr.widthEnd - tr.widthStart) * u) * 0.5f;
            alpha = tr.opacityStart + (tr.opacityEnd - tr.opacityStart) * u;
            col = cStartLin * (1.f - u) + cEndLin * u;
            Vec3 rel = cur - cam.position;
            leftRel = rel - side * halfW;
            rightRel = rel + side * halfW;
        };

        Vec3 prevL{}, prevR{}, prevCol{};
        float prevU = 0.f, prevA = 0.f;
        makeEdge(0, prevL, prevR, prevU, prevA, prevCol);
        for (std::size_t i = 1; i < n; ++i) {
            Vec3 curL{}, curR{}, curCol{};
            float curU = 0.f, curA = 0.f;
            makeEdge(i, curL, curR, curU, curA, curCol);
            auto pushV = [&](Vec3 p, float a, float u, float v, Vec3 c) {
                trailVertScratch.push_back({float(p.x), float(p.y), float(p.z), a, u, v,
                                            float(c.x), float(c.y), float(c.z)});
            };
            pushV(prevL, prevA, prevU, 0.f, prevCol);
            pushV(prevR, prevA, prevU, 1.f, prevCol);
            pushV(curR, curA, curU, 1.f, curCol);
            pushV(prevL, prevA, prevU, 0.f, prevCol);
            pushV(curR, curA, curU, 1.f, curCol);
            pushV(curL, curA, curU, 0.f, curCol);
            prevL = curL;
            prevR = curR;
            prevU = curU;
            prevA = curA;
            prevCol = curCol;
        }
        if (trailVertScratch.empty())
            continue;
        if (!trailShaderActive) {
            glDisable(GL_CULL_FACE);
            glEnable(GL_BLEND);
            trailProg.use();
            trailShaderActive = true;
        }
        glBlendFunc(GL_SRC_ALPHA,
                    tr.blend == BlendStyle::Additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        trailGpu.upload(trailVertScratch, DynamicDraw);
        trailGpu.draw();
        if (stats && recordStats) {
            ++stats->drawCalls;
            ++stats->renderedInstances;
            stats->renderedTriangles += unsigned(trailVertScratch.size() / 3);
        }
    }
}

void Renderer::drawDebugGeometry(const Camera &cam, const DebugDraw &dbg, bool outputLinear) {
    if (dbg.empty() || !debugVao || !debugVbo)
        return;

    auto uploadAndDraw = [&](const std::vector<DebugVertex> &verts, GLenum mode) {
        if (verts.empty())
            return;
        std::size_t bytes = verts.size() * sizeof(DebugVertex);
        gl.BindBuffer(ArrayBuffer, debugVbo);
        if (bytes > debugVboCapacity) {
            debugVboCapacity = std::max(bytes, debugVboCapacity * 2);
            gl.BufferData(ArrayBuffer, std::ptrdiff_t(debugVboCapacity), nullptr, StreamDraw);
        }
        gl.BufferSubData(ArrayBuffer, 0, std::ptrdiff_t(bytes), verts.data());
        glDrawArrays(mode, 0, GLsizei(verts.size()));
    };

    debugProg.use();
    debugProg.uniform("camPos", cam.position);
    debugProg.integer("outputLinear", outputLinear ? 1 : 0);

    gl.BindVertexArray(debugVao);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glLineWidth(1.0f);

    if (!dbg.depthLines.empty()) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        uploadAndDraw(dbg.depthLines, GL_LINES);
    }
    if (!dbg.xrayLines.empty() || !dbg.xrayTris.empty()) {
        glDisable(GL_DEPTH_TEST);
        if (!dbg.xrayLines.empty())
            uploadAndDraw(dbg.xrayLines, GL_LINES);
        if (!dbg.xrayTris.empty())
            uploadAndDraw(dbg.xrayTris, GL_TRIANGLES);
        glEnable(GL_DEPTH_TEST);
    }

    gl.BindBuffer(ArrayBuffer, 0);
    gl.BindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
}
} // namespace sos
