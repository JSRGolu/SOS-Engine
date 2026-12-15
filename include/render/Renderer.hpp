#pragma once
#include "core/EventQueue.hpp"
#include "mesh/ChunkMesher.hpp"
#include "physics/RigidBody.hpp"
#include "render/Camera.hpp"
#include "render/DebugDraw.hpp"
#include "render/FrameSize.hpp"
#include "render/FrameStats.hpp"
#include "render/Frustum.hpp"
#include "render/GpuMesh.hpp"
#include "render/Projection.hpp"
#include "render/RenderTarget.hpp"
#include "render/ShaderProgram.hpp"
#include "render/ShadowMap.hpp"
#include "render/SkyProbe.hpp"
#include "render/TextureCache.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/SceneLighting.hpp"
#include "scene/SkinnedMeshComponent.hpp"
#include "scene/TransformComponent.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>
namespace sos {
/// High-throughput OpenGL 3.3 Core renderer with 6-plane frustum culling, automatic and explicit
/// GPU instancing, 6-channel PBR texture mapping, 128-bone GPU skeletal skinning, alpha-cutout
/// shadows, sorted translucent PBR glass/additive blending, GPU-instanced HDR particles, 3D ribbon
/// trails, and dynamic Rayleigh/Mie atmospheric sky + analytic height fog.
class Scene;
class Renderer {
    struct LightBasis {
        Vec3 x, y, z, snap;
        double range = 48;
    };
    struct Vec4Clip {
        float x = 0, y = 0, z = 0, w = 1;
    };
    // Exact 80-byte per-instance GPU vertex payload (attributes 4..8, divisor 1).
    struct InstanceGpu {
        float col0[4];        // xyz = world col0, w = relOffset.x
        float col1[4];        // xyz = world col1, w = relOffset.y
        float col2[4];        // xyz = world col2, w = relOffset.z
        float tintEm[4];      // rgb = combined tint, a = emission
        float originProbe[4]; // xyz = worldOriginMod, w = localProbeBlend
    };
    // Exact 48-byte per-particle GPU billboard instance payload (attributes 1..3, divisor 1).
    struct ParticleGpu {
        float posSize[4];    // xyz = relPos, w = size
        float colorAlpha[4]; // rgb = linear HDR color, a = alpha
        float velRot[4];     // xyz = vel (if stretched), w = rotRad or -stretchFactor
    };
    // Exact 688-byte std140 UBO layout matching FrameBlock in LightingShaders.hpp.
    struct FrameBlock {
        float forwardAspect[4];
        float rightFocal[4];
        float projParams[4];
        float sunDirTime[4];
        float sunlightHorizon[4];
        float ambientEnv[4];
        float groundFillFlags[4];
        float fogShadowFlags[4];
        float clipPlane[4];
        float lightX0SnapX[4];
        float lightY0SnapY[4];
        float lightZ0SnapZ[4];
        float lightX1SnapX[4];
        float lightY1SnapY[4];
        float lightZ1SnapZ[4];
        float lampPosRange[8][4];
        float lampColInner[8][4];
        float lampDirOuter[8][4];
        float lightMeta[4];
        float heightFogParams[4];
        float heightFogColorSun[4];
        float skyMeta[4];
    };
    struct SceneLocs {
        GLint offset, col0, col1, col2, worldOriginMod, tint, emission, localProbeBlend;
        GLint depthPass, instanced, skinned;
        GLint roughness, metallic, uvScale, normalStrength, heightScale, aoStrength, emissiveColor;
        GLint opacity, alphaCutoff, alphaMode;
        GLint pbrEnabled, terrainMode, useTriplanar, hasAlbedoMap, hasRoughnessMap, hasUv,
            planarWater, hasNormalMap, hasHeightMap, hasEmissiveMap, hasAoMap, packedMr;
    };
    struct DepthLocs {
        GLint offset, col0, col1, col2, depthPass, instanced, skinned;
        GLint uvScale, alphaCutoff, alphaTest;
    };
    struct SkyLocs {
        GLint forward, right, sunDirection, sunlight, horizonColor, zenithColor, heightFogColor;
        GLint aspect, focal, timeSec, cloudCoverage, cloudSpeed, heightFogDensity;
        GLint linearOutput, nightStars;
    };
    struct ParticleLocs {
        GLint spriteTex, isAdditive;
    };
    struct AssetKey {
        MeshAsset mesh;
        UvAsset uvs;
        SkinDataPtr skin;
        bool operator<(const AssetKey &o) const;
    };
    struct BatchKey {
        GpuMesh *mesh = nullptr;
        GLuint albedoTex = 0, roughTex = 0, normalTex = 0, heightTex = 0, emissiveTex = 0,
               aoTex = 0;
        float roughness = .85f, metallic = 0.f, uvScale = 1.f;
        float normalStrength = 1.f, heightScale = 0.f, aoStrength = 1.f;
        float emissiveR = 1.f, emissiveG = 1.f, emissiveB = 1.f;
        float opacity = 1.f, alphaCutoff = .5f;
        AlphaMode alphaMode = AlphaMode::Opaque;
        BlendStyle blendStyle = BlendStyle::Alpha;
        bool pbr = false, triplanar = false, doubleSided = false, flipped = false, isWater = false,
             packedMr = false;
        bool operator==(const BatchKey &) const = default;
        bool operator<(const BatchKey &o) const;
    };
    struct ExtractedItem {
        BatchKey key;
        WorldTransform world;
        Vec3 tint{1, 1, 1};
        float emission = 0;
        double boundRadius = 1;
        double distSq = 0;
        float maxDrawDist = 0, shadowMaxDist = 0;
        bool castsShadow = true;
    };
    struct SkinnedItem {
        ExtractedItem item;
        std::vector<float> boneFloats; // count * 16 column-major floats (max 128 * 16)
    };
    struct InstanceCluster {
        Vec3 center{};
        double radius = 0;
        std::size_t start = 0, count = 0;
    };
    struct CachedInstance {
        WorldTransform world;
        Vec3 tint{1, 1, 1};
        float emission = 0;
        double boundRadius = 1;
        bool flipped = false;
    };
    struct InstancedCache {
        std::vector<CachedInstance> items;
        std::vector<InstanceCluster> clusters;
        WorldTransform lastEntityWorld{};
        bool initialized = false;
    };
    struct ParticleBatchItem {
        GLuint spriteTex = 0;
        BlendStyle blend = BlendStyle::Additive;
        double distSq = 0;
        ParticleGpu gpu{};
    };

    struct TerrainPatchGpu {
        std::unique_ptr<GpuMesh> mesh;
        std::uint64_t version = 0;
    };
    struct TerrainGpu {
        std::vector<TerrainPatchGpu> patches;
        GLuint splatTex = 0;
        int splatW = 0, splatH = 0;
        std::uint64_t layoutVersion = 0;
        std::uint64_t splatVersion = 0;
    };

    EventQueue retirements;
    std::vector<Subscription> connections;
    GlFunctions &gl;
    ShaderProgram scene, sky, depthOnly, particleProg, trailProg, debugProg;
    SceneLocs sceneLocs{};
    DepthLocs depthLocs{};
    SkyLocs skyLocs{};
    ParticleLocs particleLocs{};
    GLuint frameUbo = 0, boneUbo = 0, instanceVbo = 0;
    GLuint particleQuadVao = 0, particleQuadVbo = 0, particleInstanceVbo = 0;
    GLuint debugVao = 0, debugVbo = 0;
    std::size_t instanceVboCapacity = 0, particleVboCapacity = 0, debugVboCapacity = 0;
    ShadowMap shadowMap;
    SkyProbe skyProbe;
    TextureCache textures;
    RenderTarget planarTarget;
    std::map<std::uint64_t, std::unique_ptr<SkyProbe>> localProbes;
    std::map<std::uint64_t, InstancedCache> instancedCaches;
    std::map<std::uint64_t, TerrainGpu> terrainGpus;
    GpuMesh sphere, box, skyTriangle, trailGpu;
    std::map<AssetKey, GpuMesh> assets;
    std::unordered_map<Coord, GpuMesh, CoordHash> tiles;
    // Reusable per-frame scratch buffers (zero per-frame heap churn after warmup).
    std::vector<ExtractedItem> frameItems;
    std::vector<ExtractedItem> translucentItems;
    std::vector<SkinnedItem> skinnedItems;
    std::vector<SkinnedItem> translucentSkinnedItems;
    std::vector<std::size_t> visibleIndices;
    std::vector<InstanceGpu> instanceScratch;
    std::vector<ParticleBatchItem> particleScratch;
    std::vector<ParticleGpu> particleUpload;
    Mesh trailVertScratch;
    struct DrawBatch {
        BatchKey key;
        std::size_t start = 0, count = 0;
        double minDistSq = 0;
    };
    std::vector<DrawBatch> batchScratch;
    std::vector<std::pair<double, std::pair<Coord, GpuMesh *>>> visibleChunks;

    std::uint64_t terrainSeed = 0;
    unsigned planarCounter = 0;
    bool hasPlanarImage = false;
    double elapsedTime = 0;

    void resolveLocs();
    void initParticleQuad();
    GpuMesh &ensureAsset(const MeshAsset &, const UvAsset & = {}, const SkinDataPtr & = {});
    BatchKey buildBatchKey(GpuMesh &gpu, const MaterialAsset *mat, bool allowPbr, bool doubleSided,
                           bool flipped, bool skipTextures = false);
    void uploadInstances(std::span<const InstanceGpu>);
    void uploadParticles(std::span<const ParticleGpu>);
    void populateLights(FrameBlock &, const Camera &, Vec3 forward, const Scene *);
    void extractFrame(const Camera &, const Scene *, bool allowPbr);
    void drawGeometry(const Camera &, std::span<const RigidBody>, const Scene *, int depthMode,
                      const LightBasis *cullBasis, const Frustum *frustum, bool skipPlanar,
                      bool forcePbr, bool recordStats, const SkyProbe *activeLocalProbe,
                      Vec3 localProbePos, float localProbeRadius, float localProbeIntensity);
    void drawTranslucent(const Camera &, const Frustum *, bool skipPlanar, bool recordStats,
                         const SkyProbe *activeLocalProbe, Vec3 localProbePos,
                         float localProbeRadius, float localProbeIntensity);
    void drawParticlesAndTrails(const Camera &, const Scene *, const Frustum *, bool recordStats);
    void drawDebugGeometry(const Camera &, const DebugDraw &, bool outputLinear);
    void renderPass(const Camera &, Vec3 forward, Vec3 right, std::span<const RigidBody>,
                    PixelSize viewport, double aspect, const Projection &, int radius, bool wire,
                    const Scene *, bool outputLinear, bool allowPbr, bool skipPlanar,
                    Vec4Clip clipPlane, bool useClipPlane, bool useShadows, bool allowPrePass);
    void updateLocalProbes(const Scene *, std::span<const RigidBody>, int radius);
    void updatePlanarReflection(const Camera &, std::span<const RigidBody>, PixelSize sceneSize,
                                double aspect, const Projection &, int radius, const Scene *,
                                double waterY);
    void renderView(const Camera &, std::span<const RigidBody>, PixelSize viewport, double aspect,
                    int radius, bool wire, const Scene *);

  public:
    SceneLighting defaultLighting; // Used by direct renderer clients without a Scene.
    Projection defaultProjection;  // Likewise; a Scene supplies rig.projection.
    FrameStats *stats = nullptr; // Optional pass timing and draw/cull telemetry.
    /// Optional projection override (e.g. Edit Mode viewport camera) taking precedence over Scene::rig.projection.
    const Projection *projectionOverride = nullptr;
    /// Optional 3D debug geometry (grids, gizmos, bounds) drawn only on the main pass (never in probes/planar reflections).
    const DebugDraw *debugDraw = nullptr;
    /// When true, sky and geometry output linear HDR values (for PresentPass) and enable PBR.
    /// Defaults to false so direct Renderer::render() callers remain display-encoded.
    bool linearOutput = false;
    /// Optional depth pre-pass for dense indoor/urban scenes with heavy fragment overdraw.
    bool depthPrePass = false;

    explicit Renderer(GlFunctions &);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    void observe(WorldState &);
    void cleanup(std::size_t budget) { retirements.dispatch(budget); }
    void upload(Coord, const Mesh &);
    void release(Coord);
    /// Advances animation clock (water ripples, scrolling clouds, twinkling stars).
    void advanceTime(double dt) { elapsedTime += dt; }
    /// Draws into the bound framebuffer with a viewport of width x height.
    void render(const Camera &, std::span<const RigidBody>, unsigned width, unsigned height,
                int radius, bool wire, const Scene *entities = nullptr);
    /// Draws into the bound framebuffer at frame.scene pixels, using the drawable aspect ratio.
    void render(const Camera &, std::span<const RigidBody>, const FrameSize &frame, int radius,
                bool wire, const Scene *entities = nullptr);
    size_t resident() const { return tiles.size(); }
    /// Approximate GPU memory owned by shadow maps, probes and planar reflection targets.
    std::size_t auxTargetBytes() const;
};
} // namespace sos
