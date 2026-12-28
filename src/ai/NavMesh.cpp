#include "ai/NavMesh.hpp"
#include "ai/NavAgentComponent.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelAsset.hpp"
#include "assets/ModelLoader.hpp"
#include "core/Log.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/ColliderComponent.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <DetourCrowd.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace sos {
namespace {

std::atomic<std::uint64_t> gNextNavMeshId{1};

constexpr std::uint64_t kMaxGridCells = 16ull * 1024ull * 1024ull;
constexpr char kSosNavMagic[8] = {'S', 'O', 'S', 'N', 'A', 'V', '0', '1'};
constexpr std::uint32_t kSosNavVersion = 1u;

class SosRcContext final : public rcContext {
  public:
    SosRcContext() : rcContext(true) {}

  protected:
    void doLog(const rcLogCategory category, const char *msg, const int len) override {
        if (!msg || len <= 0)
            return;
        std::string text("Recast: ");
        text.append(msg, std::size_t(len));
        switch (category) {
        case RC_LOG_WARNING:
            Log::warn(text);
            break;
        case RC_LOG_ERROR:
            Log::error(text);
            break;
        case RC_LOG_PROGRESS:
        default:
            Log::debug(text);
            break;
        }
    }
};

struct BakeGeometry {
    std::vector<float> verts;
    std::vector<int> tris;

    static bool isFiniteVec(const Vec3 &v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    int pushVert(const Vec3 &p) {
        const int idx = int(verts.size() / 3);
        verts.push_back(p.x);
        verts.push_back(p.y);
        verts.push_back(p.z);
        return idx;
    }

    void pushTri(const Vec3 &a, const Vec3 &b, const Vec3 &c) {
        if (!isFiniteVec(a) || !isFiniteVec(b) || !isFiniteVec(c))
            return;
        const int base = pushVert(a);
        pushVert(b);
        pushVert(c);
        tris.push_back(base);
        tris.push_back(base + 1);
        tris.push_back(base + 2);
    }

    void appendMesh(const Mesh &mesh, const WorldTransform &wt) {
        if (mesh.size() < 3)
            return;
        const std::size_t triCount = mesh.size() / 3;
        verts.reserve(verts.size() + triCount * 9);
        tris.reserve(tris.size() + triCount * 3);
        for (std::size_t i = 0; i + 2 < mesh.size(); i += 3) {
            const Vec3 a = wt.transformPoint(Vec3(mesh[i].x, mesh[i].y, mesh[i].z));
            const Vec3 b = wt.transformPoint(Vec3(mesh[i + 1].x, mesh[i + 1].y, mesh[i + 1].z));
            const Vec3 c = wt.transformPoint(Vec3(mesh[i + 2].x, mesh[i + 2].y, mesh[i + 2].z));
            pushTri(a, b, c);
        }
    }
};

void appendBoxCollider(BakeGeometry &geo, const WorldTransform &wt, const ColliderComponent &col) {
    const Vec3 scl = wt.extractScale();
    const Vec3 absS{std::max(0.05f, std::abs(scl.x)), std::max(0.05f, std::abs(scl.y)),
                    std::max(0.05f, std::abs(scl.z))};
    const Vec3 hx{std::max(0.02f, col.half.x * absS.x), std::max(0.02f, col.half.y * absS.y),
                  std::max(0.02f, col.half.z * absS.z)};
    const Quat wq = wt.extractRotation();
    const Vec3 center = wt.position + rotateVec(wq, col.offset * absS);

    Vec3 corners[8];
    for (int i = 0; i < 8; ++i) {
        const Vec3 lp{(i & 1) ? hx.x : -hx.x, (i & 2) ? hx.y : -hx.y, (i & 4) ? hx.z : -hx.z};
        corners[i] = center + rotateVec(wq, lp);
        if (!BakeGeometry::isFiniteVec(corners[i]))
            return;
    }

    const int base = int(geo.verts.size() / 3);
    for (const auto &c : corners)
        geo.pushVert(c);

    static constexpr int kBoxIndices[36] = {
        0, 1, 5, 0, 5, 4, // -Y
        2, 6, 7, 2, 7, 3, // +Y
        0, 4, 6, 0, 6, 2, // -X
        1, 3, 7, 1, 7, 5, // +X
        0, 2, 3, 0, 3, 1, // -Z
        4, 5, 7, 4, 7, 6  // +Z
    };
    for (int idx : kBoxIndices)
        geo.tris.push_back(base + idx);
}

void appendSphereCollider(BakeGeometry &geo, const WorldTransform &wt,
                          const ColliderComponent &col) {
    const Vec3 scl = wt.extractScale();
    const Vec3 absS{std::max(0.05f, std::abs(scl.x)), std::max(0.05f, std::abs(scl.y)),
                    std::max(0.05f, std::abs(scl.z))};
    const float maxS = std::max({absS.x, absS.y, absS.z});
    const float r = std::max(0.02f, float(col.radius) * maxS);
    const Quat wq = wt.extractRotation();
    const Vec3 center = wt.position + rotateVec(wq, col.offset * absS);
    if (!BakeGeometry::isFiniteVec(center) || !std::isfinite(r))
        return;

    constexpr int kStacks = 8;
    constexpr int kSlices = 12;

    const int topIdx = geo.pushVert(center + rotateVec(wq, Vec3{0.f, r, 0.f}));
    std::vector<int> ringStarts;
    ringStarts.reserve(kStacks - 1);
    for (int i = 1; i < kStacks; ++i) {
        const float theta = float(pi) * float(i) / float(kStacks);
        const float sinT = std::sin(theta);
        const float cosT = std::cos(theta);
        const int ringBase = int(geo.verts.size() / 3);
        ringStarts.push_back(ringBase);
        for (int j = 0; j < kSlices; ++j) {
            const float phi = float(2.0 * pi) * float(j) / float(kSlices);
            const Vec3 lp{r * sinT * std::cos(phi), r * cosT, r * sinT * std::sin(phi)};
            geo.pushVert(center + rotateVec(wq, lp));
        }
    }
    const int botIdx = geo.pushVert(center + rotateVec(wq, Vec3{0.f, -r, 0.f}));

    // Top cap
    for (int j = 0; j < kSlices; ++j) {
        const int jn = (j + 1) % kSlices;
        geo.tris.push_back(topIdx);
        geo.tris.push_back(ringStarts[0] + jn);
        geo.tris.push_back(ringStarts[0] + j);
    }
    // Middle quads
    for (int i = 0; i + 1 < int(ringStarts.size()); ++i) {
        const int r0 = ringStarts[std::size_t(i)];
        const int r1 = ringStarts[std::size_t(i + 1)];
        for (int j = 0; j < kSlices; ++j) {
            const int jn = (j + 1) % kSlices;
            geo.tris.push_back(r0 + j);
            geo.tris.push_back(r0 + jn);
            geo.tris.push_back(r1 + jn);

            geo.tris.push_back(r0 + j);
            geo.tris.push_back(r1 + jn);
            geo.tris.push_back(r1 + j);
        }
    }
    // Bottom cap
    const int lastRing = ringStarts.back();
    for (int j = 0; j < kSlices; ++j) {
        const int jn = (j + 1) % kSlices;
        geo.tris.push_back(lastRing + j);
        geo.tris.push_back(lastRing + jn);
        geo.tris.push_back(botIdx);
    }
}

void appendCapsuleCollider(BakeGeometry &geo, const WorldTransform &wt,
                           const ColliderComponent &col) {
    const Vec3 scl = wt.extractScale();
    const Vec3 absS{std::max(0.05f, std::abs(scl.x)), std::max(0.05f, std::abs(scl.y)),
                    std::max(0.05f, std::abs(scl.z))};
    const float rad = std::max(0.02f, float(col.radius) * std::max(absS.x, absS.z));
    const float halfSeg = std::max(0.01f, float(col.segment) * absS.y);
    const Quat wq = wt.extractRotation();
    const Vec3 center = wt.position + rotateVec(wq, col.offset * absS);
    if (!BakeGeometry::isFiniteVec(center) || !std::isfinite(rad) || !std::isfinite(halfSeg))
        return;

    constexpr int kHemiStacks = 4;
    constexpr int kSlices = 12;

    const int topIdx = geo.pushVert(center + rotateVec(wq, Vec3{0.f, halfSeg + rad, 0.f}));
    std::vector<int> ringStarts;
    ringStarts.reserve(kHemiStacks * 2);

    // Upper hemisphere rings (including equator at y = +halfSeg)
    for (int i = 1; i <= kHemiStacks; ++i) {
        const float theta = float(0.5 * pi) * float(i) / float(kHemiStacks);
        const float sinT = std::sin(theta);
        const float cosT = std::cos(theta);
        const int ringBase = int(geo.verts.size() / 3);
        ringStarts.push_back(ringBase);
        for (int j = 0; j < kSlices; ++j) {
            const float phi = float(2.0 * pi) * float(j) / float(kSlices);
            const Vec3 lp{rad * sinT * std::cos(phi), halfSeg + rad * cosT,
                          rad * sinT * std::sin(phi)};
            geo.pushVert(center + rotateVec(wq, lp));
        }
    }
    // Lower hemisphere rings (starting with equator at y = -halfSeg)
    for (int i = 0; i < kHemiStacks; ++i) {
        const float theta = float(0.5 * pi) + float(0.5 * pi) * float(i) / float(kHemiStacks);
        const float sinT = std::sin(theta);
        const float cosT = std::cos(theta);
        const int ringBase = int(geo.verts.size() / 3);
        ringStarts.push_back(ringBase);
        for (int j = 0; j < kSlices; ++j) {
            const float phi = float(2.0 * pi) * float(j) / float(kSlices);
            const Vec3 lp{rad * sinT * std::cos(phi), -halfSeg + rad * cosT,
                          rad * sinT * std::sin(phi)};
            geo.pushVert(center + rotateVec(wq, lp));
        }
    }
    const int botIdx = geo.pushVert(center + rotateVec(wq, Vec3{0.f, -(halfSeg + rad), 0.f}));

    for (int j = 0; j < kSlices; ++j) {
        const int jn = (j + 1) % kSlices;
        geo.tris.push_back(topIdx);
        geo.tris.push_back(ringStarts[0] + jn);
        geo.tris.push_back(ringStarts[0] + j);
    }
    for (int i = 0; i + 1 < int(ringStarts.size()); ++i) {
        const int r0 = ringStarts[std::size_t(i)];
        const int r1 = ringStarts[std::size_t(i + 1)];
        for (int j = 0; j < kSlices; ++j) {
            const int jn = (j + 1) % kSlices;
            geo.tris.push_back(r0 + j);
            geo.tris.push_back(r0 + jn);
            geo.tris.push_back(r1 + jn);

            geo.tris.push_back(r0 + j);
            geo.tris.push_back(r1 + jn);
            geo.tris.push_back(r1 + j);
        }
    }
    const int lastRing = ringStarts.back();
    for (int j = 0; j < kSlices; ++j) {
        const int jn = (j + 1) % kSlices;
        geo.tris.push_back(lastRing + j);
        geo.tris.push_back(lastRing + jn);
        geo.tris.push_back(botIdx);
    }
}

void appendGltfGeometry(const std::string &path, const WorldTransform &entityWt,
                        std::unordered_map<std::string, ModelAssetPtr> &cache, BakeGeometry &geo) {
    if (path.empty())
        return;

    ModelAssetPtr model;
    if (auto it = cache.find(path); it != cache.end()) {
        model = it->second;
    } else {
        auto res = ModelLoader::loadGltf(AssetPaths::utf8ToPath(path));
        if (!res.ok()) {
            Log::warn("NavMesh: failed to load glTF '" + path + "': " + res.error);
            cache.emplace(path, nullptr);
            return;
        }
        model = res.value;
        cache.emplace(path, model);
    }
    if (!model || model->subMeshes.empty())
        return;

    if (model->nodes.empty()) {
        for (const auto &sm : model->subMeshes) {
            if (sm.mesh)
                geo.appendMesh(*sm.mesh, entityWt);
        }
        return;
    }

    const std::size_t n = model->nodes.size();
    std::vector<WorldTransform> nodeWorld(n);
    std::vector<std::uint8_t> state(n, 0); // 0=unvisited, 1=visiting, 2=done
    std::vector<std::size_t> chain;
    auto localOf = [&](std::size_t idx) -> WorldTransform {
        const auto &node = model->nodes[idx];
        TransformComponent tc;
        tc.position = node.position;
        tc.orientation = node.rotation;
        tc.scale = node.scale;
        return tc.toWorld();
    };
    for (std::size_t start = 0; start < n; ++start) {
        if (state[start] == 2)
            continue;
        chain.clear();
        std::size_t cur = start;
        bool cycle = false;
        while (true) {
            if (state[cur] == 2)
                break;
            if (state[cur] == 1) {
                cycle = true;
                break;
            }
            state[cur] = 1;
            chain.push_back(cur);
            const int p = model->nodes[cur].parentIndex;
            if (p < 0 || std::size_t(p) >= n)
                break;
            cur = std::size_t(p);
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const std::size_t idx = *it;
            const WorldTransform local = localOf(idx);
            const int p = model->nodes[idx].parentIndex;
            if (!cycle && p >= 0 && std::size_t(p) < n && state[std::size_t(p)] == 2)
                nodeWorld[idx] = WorldTransform::compose(nodeWorld[std::size_t(p)], local);
            else
                nodeWorld[idx] = local;
            state[idx] = 2;
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        const WorldTransform worldXf = WorldTransform::compose(entityWt, nodeWorld[i]);
        for (int smIdx : model->nodes[i].subMeshes) {
            if (smIdx < 0 || std::size_t(smIdx) >= model->subMeshes.size())
                continue;
            const auto &sm = model->subMeshes[std::size_t(smIdx)];
            if (sm.mesh)
                geo.appendMesh(*sm.mesh, worldXf);
        }
    }
}

bool validSettings(const NavMeshSettings &s) {
    if (!std::isfinite(s.cellSize) || !std::isfinite(s.cellHeight) ||
        !std::isfinite(s.agentHeight) || !std::isfinite(s.agentRadius) ||
        !std::isfinite(s.agentMaxClimb) || !std::isfinite(s.agentMaxSlopeDeg)) {
        return false;
    }
    if (s.cellSize <= 0.01f || s.cellHeight <= 0.01f)
        return false;
    if (s.agentRadius <= 0.f || s.agentHeight <= 0.f || s.agentMaxClimb < 0.f)
        return false;
    if (s.agentMaxSlopeDeg < 0.f || s.agentMaxSlopeDeg >= 90.f)
        return false;
    return true;
}

template <class T> bool writePod(std::ofstream &os, const T &val) {
    os.write(reinterpret_cast<const char *>(&val), sizeof(T));
    return os.good();
}

template <class T> bool readPod(std::ifstream &is, T &val) {
    is.read(reinterpret_cast<char *>(&val), sizeof(T));
    return is.good();
}

} // namespace

struct NavMesh::Impl {
    std::uint64_t id = 0;
    dtNavMesh *navMesh = nullptr;
    dtNavMeshQuery *navQuery = nullptr;
    dtCrowd *crowd = nullptr;
    NavMeshSettings settings{};
    std::unordered_map<std::uint64_t, int> entityToAgent;

    ~Impl() {
        if (crowd)
            dtFreeCrowd(crowd);
        if (navQuery)
            dtFreeNavMeshQuery(navQuery);
        if (navMesh)
            dtFreeNavMesh(navMesh);
    }

    bool initFrom(dtNavMesh *nm, const NavMeshSettings &s) {
        if (!nm)
            return false;
        dtNavMeshQuery *nq = dtAllocNavMeshQuery();
        if (!nq || dtStatusFailed(nq->init(nm, 2048))) {
            dtFreeNavMesh(nm);
            if (nq)
                dtFreeNavMeshQuery(nq);
            return false;
        }
        dtCrowd *cr = dtAllocCrowd();
        if (!cr || !cr->init(128, s.agentRadius, nm)) {
            dtFreeNavMeshQuery(nq);
            dtFreeNavMesh(nm);
            if (cr)
                dtFreeCrowd(cr);
            return false;
        }
        navMesh = nm;
        navQuery = nq;
        crowd = cr;
        settings = s;
        return true;
    }
};

NavMesh::NavMesh() : impl_(std::make_unique<Impl>()) {
    impl_->id = gNextNavMeshId.fetch_add(1, std::memory_order_relaxed);
}
NavMesh::~NavMesh() = default;

bool NavMesh::valid() const { return impl_ && impl_->navMesh != nullptr; }
std::uint64_t NavMesh::id() const { return impl_ ? impl_->id : 0; }

std::shared_ptr<NavMesh> NavMesh::bakeFromScene(const Scene &scene,
                                                const NavMeshSettings &settings) {
    if (!validSettings(settings)) {
        Log::warn("NavMesh::bakeFromScene rejected invalid NavMeshSettings");
        return nullptr;
    }

    BakeGeometry geo;
    std::unordered_map<std::string, ModelAssetPtr> gltfCache;

    for (const auto &ce : scene.entities()) {
        if (!ce.active())
            continue;

        const auto *rb = ce.tryGet<RigidBodyComponent>();
        if (rb && rb->motion != MotionType::Static)
            continue;
        if (ce.has<CharacterControllerComponent>() || ce.has<NavAgentComponent>())
            continue;

        const WorldTransform wt = scene.worldTransform(ce, false);

        bool bakedMeshComponent = false;
        const auto *mc = ce.tryGet<MeshComponent>();
        if (mc && mc->visible && mc->asset && !mc->asset->empty()) {
            geo.appendMesh(*mc->asset, wt);
            bakedMeshComponent = true;
        }

        if (const auto *tc = ce.tryGet<TerrainComponent>(); tc && tc->asset && tc->asset->valid()) {
            const TerrainAsset &ta = *tc->asset;
            const float halfW = ta.halfWidth();
            const float halfH = ta.halfDepth();
            const int base = int(geo.verts.size() / 3);
            const std::size_t vertCount = std::size_t(ta.width) * std::size_t(ta.height);
            std::vector<bool> validVert(vertCount, false);
            geo.verts.reserve(geo.verts.size() + vertCount * 3);

            for (int z = 0; z < ta.height; ++z) {
                for (int x = 0; x < ta.width; ++x) {
                    const std::size_t idx = std::size_t(z) * std::size_t(ta.width) + std::size_t(x);
                    const float h = ta.heights[idx];
                    const Vec3 lp{float(x) * ta.cellSize - halfW, std::isfinite(h) ? h : 0.f,
                                  float(z) * ta.cellSize - halfH};
                    const Vec3 wp = wt.transformPoint(lp);
                    const bool ok =
                        std::isfinite(h) && !ta.isHoleSample(x, z) && BakeGeometry::isFiniteVec(wp);
                    validVert[idx] = ok;
                    geo.pushVert(ok ? wp : Vec3{0.f, 0.f, 0.f});
                }
            }
            for (int z = 0; z + 1 < ta.height; ++z) {
                for (int x = 0; x + 1 < ta.width; ++x) {
                    if (ta.isCellHole(x, z))
                        continue;
                    const std::size_t i00 = std::size_t(z) * std::size_t(ta.width) + std::size_t(x);
                    const std::size_t i10 = i00 + 1;
                    const std::size_t i01 = i00 + std::size_t(ta.width);
                    const std::size_t i11 = i01 + 1;
                    if (!validVert[i00] || !validVert[i10] || !validVert[i01] || !validVert[i11])
                        continue;
                    geo.tris.push_back(base + int(i00));
                    geo.tris.push_back(base + int(i01));
                    geo.tris.push_back(base + int(i11));
                    geo.tris.push_back(base + int(i00));
                    geo.tris.push_back(base + int(i11));
                    geo.tris.push_back(base + int(i10));
                }
            }
        }

        if (const auto *col = ce.tryGet<ColliderComponent>(); col && !col->isTrigger) {
            switch (col->shape) {
            case Shape::Box:
                appendBoxCollider(geo, wt, *col);
                break;
            case Shape::Sphere:
                appendSphereCollider(geo, wt, *col);
                break;
            case Shape::Capsule:
                appendCapsuleCollider(geo, wt, *col);
                break;
            case Shape::Mesh:
            case Shape::ConvexHull:
                if (!bakedMeshComponent && mc && mc->asset && !mc->asset->empty())
                    geo.appendMesh(*mc->asset, wt);
                break;
            }
        }

        if (const auto *im = ce.tryGet<InstancedMeshComponent>();
            im && im->visible && im->asset && !im->asset->empty()) {
            for (const auto &inst : im->instances) {
                TransformComponent instTc;
                instTc.position = inst.position;
                instTc.rotation = inst.rotation;
                instTc.scale = inst.scale;
                const WorldTransform instWt = WorldTransform::compose(wt, instTc.toWorld());
                geo.appendMesh(*im->asset, instWt);
            }
        }

        if (const auto *gm = ce.tryGet<GltfModelComponent>(); gm && !gm->path.empty())
            appendGltfGeometry(gm->path, wt, gltfCache, geo);
    }

    if (geo.verts.empty() || geo.tris.empty())
        return nullptr;

    const int nverts = int(geo.verts.size() / 3);
    const int ntris = int(geo.tris.size() / 3);

    rcConfig cfg{};
    cfg.cs = settings.cellSize;
    cfg.ch = settings.cellHeight;
    cfg.walkableSlopeAngle = settings.agentMaxSlopeDeg;
    cfg.walkableHeight = std::max(1, int(std::ceil(settings.agentHeight / cfg.ch)));
    cfg.walkableClimb = std::max(0, int(std::floor(settings.agentMaxClimb / cfg.ch)));
    cfg.walkableRadius = std::max(0, int(std::ceil(settings.agentRadius / cfg.cs)));
    cfg.maxEdgeLen = std::max(1, int(12.f / cfg.cs));
    cfg.maxSimplificationError = 1.3f;
    cfg.minRegionArea = 8 * 8;
    cfg.mergeRegionArea = 20 * 20;
    cfg.maxVertsPerPoly = 6;
    cfg.detailSampleDist = 6.f * cfg.cs;
    cfg.detailSampleMaxError = 1.f * cfg.ch;

    rcCalcBounds(geo.verts.data(), nverts, cfg.bmin, cfg.bmax);
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(cfg.bmin[i]) || !std::isfinite(cfg.bmax[i])) {
            Log::error("NavMesh::bakeFromScene encountered non-finite scene bounds");
            return nullptr;
        }
    }
    cfg.bmin[0] -= cfg.cs;
    cfg.bmin[1] -= cfg.ch;
    cfg.bmin[2] -= cfg.cs;
    cfg.bmax[0] += cfg.cs;
    cfg.bmax[1] += cfg.ch * 4.f;
    cfg.bmax[2] += cfg.cs;
    rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

    if (cfg.width <= 0 || cfg.height <= 0 ||
        std::uint64_t(cfg.width) * std::uint64_t(cfg.height) > kMaxGridCells) {
        Log::error("NavMesh::bakeFromScene grid size exceeds safety limit");
        return nullptr;
    }

    SosRcContext ctx;
    rcHeightfield *hf = rcAllocHeightfield();
    if (!hf || !rcCreateHeightfield(&ctx, *hf, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs,
                                    cfg.ch)) {
        if (hf)
            rcFreeHeightField(hf);
        return nullptr;
    }

    std::vector<unsigned char> triAreas(std::size_t(ntris), 0);
    rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, geo.verts.data(), nverts, geo.tris.data(),
                            ntris, triAreas.data());
    if (!rcRasterizeTriangles(&ctx, geo.verts.data(), nverts, geo.tris.data(), triAreas.data(),
                              ntris, *hf, cfg.walkableClimb)) {
        rcFreeHeightField(hf);
        return nullptr;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *hf);
    rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf);
    rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *hf);

    rcCompactHeightfield *chf = rcAllocCompactHeightfield();
    if (!chf ||
        !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf, *chf)) {
        rcFreeHeightField(hf);
        if (chf)
            rcFreeCompactHeightfield(chf);
        return nullptr;
    }
    rcFreeHeightField(hf);

    if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf) ||
        !rcBuildDistanceField(&ctx, *chf) ||
        !rcBuildRegions(&ctx, *chf, 0, cfg.minRegionArea, cfg.mergeRegionArea)) {
        rcFreeCompactHeightfield(chf);
        return nullptr;
    }

    rcContourSet *cset = rcAllocContourSet();
    if (!cset ||
        !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset)) {
        rcFreeCompactHeightfield(chf);
        if (cset)
            rcFreeContourSet(cset);
        return nullptr;
    }

    rcPolyMesh *pmesh = rcAllocPolyMesh();
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh)) {
        rcFreeCompactHeightfield(chf);
        rcFreeContourSet(cset);
        if (pmesh)
            rcFreePolyMesh(pmesh);
        return nullptr;
    }

    rcPolyMeshDetail *dmesh = rcAllocPolyMeshDetail();
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist,
                                         cfg.detailSampleMaxError, *dmesh)) {
        rcFreeCompactHeightfield(chf);
        rcFreeContourSet(cset);
        rcFreePolyMesh(pmesh);
        if (dmesh)
            rcFreePolyMeshDetail(dmesh);
        return nullptr;
    }

    rcFreeCompactHeightfield(chf);
    rcFreeContourSet(cset);

    for (int i = 0; i < pmesh->npolys; ++i)
        pmesh->flags[i] = 1;

    dtNavMeshCreateParams params{};
    params.verts = pmesh->verts;
    params.vertCount = pmesh->nverts;
    params.polys = pmesh->polys;
    params.polyAreas = pmesh->areas;
    params.polyFlags = pmesh->flags;
    params.polyCount = pmesh->npolys;
    params.nvp = pmesh->nvp;
    params.detailMeshes = dmesh->meshes;
    params.detailVerts = dmesh->verts;
    params.detailVertsCount = dmesh->nverts;
    params.detailTris = dmesh->tris;
    params.detailTriCount = dmesh->ntris;
    params.walkableHeight = settings.agentHeight;
    params.walkableRadius = settings.agentRadius;
    params.walkableClimb = settings.agentMaxClimb;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = cfg.cs;
    params.ch = cfg.ch;
    params.buildBvTree = true;

    unsigned char *navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) {
        rcFreePolyMesh(pmesh);
        rcFreePolyMeshDetail(dmesh);
        return nullptr;
    }
    rcFreePolyMesh(pmesh);
    rcFreePolyMeshDetail(dmesh);

    dtNavMesh *nm = dtAllocNavMesh();
    if (!nm || dtStatusFailed(nm->init(navData, navDataSize, DT_TILE_FREE_DATA))) {
        dtFree(navData);
        if (nm)
            dtFreeNavMesh(nm);
        return nullptr;
    }

    auto out = std::make_shared<NavMesh>();
    if (!out->impl_->initFrom(nm, settings))
        return nullptr;
    return out;
}

std::vector<Vec3> NavMesh::findPath(const Vec3 &start, const Vec3 &end) const {
    std::vector<Vec3> result;
    if (!valid() || !impl_->navQuery)
        return result;

    dtQueryFilter filter;
    filter.setIncludeFlags(0xFFFF);
    filter.setExcludeFlags(0);

    const float extents[3] = {4.f, 8.f, 4.f};
    const float sPos[3] = {start.x, start.y, start.z};
    const float ePos[3] = {end.x, end.y, end.z};
    dtPolyRef sRef = 0, eRef = 0;
    float sPt[3]{}, ePt[3]{};

    impl_->navQuery->findNearestPoly(sPos, extents, &filter, &sRef, sPt);
    impl_->navQuery->findNearestPoly(ePos, extents, &filter, &eRef, ePt);
    if (!sRef || !eRef)
        return result;

    constexpr int kMaxPolys = 256;
    dtPolyRef polys[kMaxPolys];
    int npolys = 0;
    impl_->navQuery->findPath(sRef, eRef, sPt, ePt, &filter, polys, &npolys, kMaxPolys);
    if (npolys <= 0)
        return result;

    float straight[kMaxPolys * 3];
    unsigned char flags[kMaxPolys];
    dtPolyRef straightPolys[kMaxPolys];
    int nstraight = 0;
    impl_->navQuery->findStraightPath(sPt, ePt, polys, npolys, straight, flags, straightPolys,
                                      &nstraight, kMaxPolys);
    result.reserve(std::size_t(nstraight));
    for (int i = 0; i < nstraight; ++i)
        result.emplace_back(straight[i * 3], straight[i * 3 + 1], straight[i * 3 + 2]);
    return result;
}

void NavMesh::updateCrowd(double dt, Scene &scene) {
    if (!valid() || !impl_->crowd || !impl_->navQuery || dt <= 0.0)
        return;

    dtCrowd *cr = impl_->crowd;
    const std::uint64_t meshId = impl_->id;

    // 1. Reap destroyed, inactive, or component-stripped entities from dtCrowd
    for (auto it = impl_->entityToAgent.begin(); it != impl_->entityToAgent.end();) {
        const std::uint64_t eid = it->first;
        const int agentIdx = it->second;
        Entity e = scene.find(eid);
        auto *na = e.valid() ? e.tryGet<NavAgentComponent>() : nullptr;
        if (!e.valid() || !e.active() || !na || na->boundNavMeshId != meshId ||
            na->crowdAgentIdx != agentIdx) {
            if (agentIdx >= 0)
                cr->removeAgent(agentIdx);
            if (na && na->boundNavMeshId == meshId && na->crowdAgentIdx == agentIdx) {
                na->crowdAgentIdx = -1;
                na->boundNavMeshId = 0;
                na->hasRequestedTarget = false;
            }
            it = impl_->entityToAgent.erase(it);
        } else {
            ++it;
        }
    }

    auto makeAgentParams = [](const NavAgentComponent &agent) {
        dtCrowdAgentParams ap{};
        ap.radius = std::max(0.05f, agent.radius);
        ap.height = std::max(0.1f, agent.height);
        ap.maxAcceleration = std::max(0.01f, agent.maxAcceleration);
        ap.maxSpeed = std::max(0.f, agent.maxSpeed);
        ap.collisionQueryRange = ap.radius * 12.f;
        ap.pathOptimizationRange = ap.radius * 30.f;
        ap.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                         DT_CROWD_OPTIMIZE_TOPO | DT_CROWD_OBSTACLE_AVOIDANCE;
        ap.obstacleAvoidanceType = 3;
        return ap;
    };

    // 2. Register new/rebound agents, sync physics displacement, and dispatch targets
    for (const auto &ce : scene.entities()) {
        Entity e = ce;
        if (!e.active())
            continue;
        auto *na = e.tryGet<NavAgentComponent>();
        if (!na)
            continue;

        const WorldTransform wt = scene.worldTransform(e, false);

        if (na->crowdAgentIdx < 0 || na->boundNavMeshId != meshId) {
            const dtCrowdAgentParams ap = makeAgentParams(*na);
            const float pos[3] = {wt.position.x, wt.position.y, wt.position.z};
            const int idx = cr->addAgent(pos, &ap);
            if (idx < 0) {
                na->crowdAgentIdx = -1;
                na->boundNavMeshId = 0;
                continue;
            }
            na->crowdAgentIdx = idx;
            na->boundNavMeshId = meshId;
            na->hasRequestedTarget = false;
            impl_->entityToAgent[e.uuid()] = idx;
        } else {
            const dtCrowdAgent *ag = cr->getAgent(na->crowdAgentIdx);
            if (!ag || !ag->active) {
                na->crowdAgentIdx = -1;
                na->boundNavMeshId = 0;
                continue;
            }
            const dtCrowdAgentParams ap = makeAgentParams(*na);
            if (std::abs(ag->params.radius - ap.radius) > 1e-4f ||
                std::abs(ag->params.height - ap.height) > 1e-4f ||
                std::abs(ag->params.maxSpeed - ap.maxSpeed) > 1e-4f ||
                std::abs(ag->params.maxAcceleration - ap.maxAcceleration) > 1e-4f) {
                cr->updateAgentParameters(na->crowdAgentIdx, &ap);
            }

            if (e.has<CharacterControllerComponent>()) {
                const Vec3 crowdPos{ag->npos[0], ag->npos[1], ag->npos[2]};
                if (length(wt.position - crowdPos) > 0.5f) {
                    if (dtCrowdAgent *editAg = cr->getEditableAgent(na->crowdAgentIdx)) {
                        const float pos[3] = {wt.position.x, wt.position.y, wt.position.z};
                        float nearest[3]{pos[0], pos[1], pos[2]};
                        dtPolyRef ref = 0;
                        if (dtStatusSucceed(impl_->navQuery->findNearestPoly(
                                pos, cr->getQueryHalfExtents(), cr->getFilter(0), &ref, nearest)) &&
                            ref) {
                            editAg->corridor.reset(ref, nearest);
                            editAg->boundary.reset();
                            editAg->npos[0] = nearest[0];
                            editAg->npos[1] = nearest[1];
                            editAg->npos[2] = nearest[2];
                            editAg->state = DT_CROWDAGENT_STATE_WALKING;
                            na->hasRequestedTarget = false;
                        }
                    }
                }
            }
        }

        const dtCrowdAgent *ag = cr->getAgent(na->crowdAgentIdx);
        if (!ag || !ag->active)
            continue;

        if (!na->hasTarget) {
            if (ag->targetState != DT_CROWDAGENT_TARGET_NONE)
                cr->resetMoveTarget(na->crowdAgentIdx);
            na->hasRequestedTarget = false;
            continue;
        }

        const float stopDist = std::max(0.f, na->stoppingDistance);
        const float dx = na->target.x - wt.position.x;
        const float dz = na->target.z - wt.position.z;
        const float distXZ = std::sqrt(dx * dx + dz * dz);

        if (distXZ <= stopDist) {
            na->arrived = true;
            if (na->autoBrake) {
                if (ag->targetState != DT_CROWDAGENT_TARGET_NONE)
                    cr->resetMoveTarget(na->crowdAgentIdx);
                na->hasRequestedTarget = false;
            }
        } else {
            na->arrived = false;
            if (!na->hasRequestedTarget || length(na->target - na->lastRequestedTarget) > 1e-3f ||
                ag->targetState == DT_CROWDAGENT_TARGET_NONE) {
                const float ext[3] = {2.f, 4.f, 2.f};
                const float tPos[3] = {na->target.x, na->target.y, na->target.z};
                dtPolyRef tRef = 0;
                float tPt[3]{};
                impl_->navQuery->findNearestPoly(tPos, ext, cr->getFilter(0), &tRef, tPt);
                if (tRef && cr->requestMoveTarget(na->crowdAgentIdx, tRef, tPt)) {
                    na->lastRequestedTarget = na->target;
                    na->hasRequestedTarget = true;
                }
            }
        }
    }

    // 3. Step Detour crowd simulation
    cr->update(float(dt), nullptr);

    // 4. Write back crowd output to CharacterControllerComponent or TransformComponent
    const float twoPi = float(2.0 * pi);
    const float rotAlpha = std::clamp(float(dt) * 10.f, 0.f, 1.f);

    for (const auto &ce : scene.entities()) {
        Entity e = ce;
        if (!e.active())
            continue;
        auto *na = e.tryGet<NavAgentComponent>();
        if (!na || na->crowdAgentIdx < 0 || na->boundNavMeshId != meshId)
            continue;
        const dtCrowdAgent *ag = cr->getAgent(na->crowdAgentIdx);
        if (!ag || !ag->active)
            continue;

        auto *cc = e.tryGet<CharacterControllerComponent>();
        const Vec3 crowdPos{ag->npos[0], ag->npos[1], ag->npos[2]};
        const Vec3 refPos = cc ? scene.worldTransform(e, false).position : crowdPos;
        Vec3 vel{ag->vel[0], 0.f, ag->vel[2]};

        if (na->hasTarget) {
            const float stopDist = std::max(0.f, na->stoppingDistance);
            const float dx = na->target.x - refPos.x;
            const float dz = na->target.z - refPos.z;
            const float distXZ = std::sqrt(dx * dx + dz * dz);
            if (distXZ <= stopDist) {
                na->arrived = true;
                if (na->autoBrake) {
                    if (ag->targetState != DT_CROWDAGENT_TARGET_NONE)
                        cr->resetMoveTarget(na->crowdAgentIdx);
                    na->hasRequestedTarget = false;
                    vel = Vec3{0.f, 0.f, 0.f};
                }
            } else {
                na->arrived = false;
            }
        } else if (na->autoBrake) {
            vel = Vec3{0.f, 0.f, 0.f};
        }

        if (cc) {
            cc->wishVelocity = vel;
        } else {
            if (e.parentId() != 0) {
                if (Entity p = scene.find(e.parentId())) {
                    const WorldTransform pwt = scene.worldTransform(p, false);
                    if (std::abs(pwt.determinant()) > 1e-9f)
                        e.transform().position =
                            transformPoint(inverseAffine(pwt.toMat4()), crowdPos);
                    else
                        e.transform().position = crowdPos;
                } else {
                    e.transform().position = crowdPos;
                }
            } else {
                e.transform().position = crowdPos;
            }
            e.transform().dirty = true;
        }

        if (length(vel) > 0.05f) {
            // SOS TransformComponent::forward() is local (0, 0, -1), so CCW +Y yaw is atan2(-vx, -vz).
            const float targetYaw = std::atan2(-vel.x, -vel.z);
            auto &tr = e.transform();
            if (tr.orientation) {
                const Quat targetQ = quatFromAxisAngle({0.f, 1.f, 0.f}, targetYaw);
                tr.orientation = slerp(*tr.orientation, targetQ, rotAlpha);
            } else {
                const float diff = std::remainder(targetYaw - tr.rotation.y, twoPi);
                tr.rotation.y = std::remainder(tr.rotation.y + diff * rotAlpha, twoPi);
            }
        }
    }
}

void NavMesh::emitDebug(DebugDraw &dbg) const {
    if (!valid())
        return;
    const dtNavMesh *nm = impl_->navMesh;
    for (int t = 0; t < nm->getMaxTiles(); ++t) {
        const dtMeshTile *tile = nm->getTile(t);
        if (!tile || !tile->header)
            continue;
        for (int p = 0; p < tile->header->polyCount; ++p) {
            const dtPoly &poly = tile->polys[p];
            if (poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION)
                continue;
            for (int i = 0; i < poly.vertCount; ++i) {
                const float *v0 = &tile->verts[poly.verts[i] * 3];
                const float *v1 = &tile->verts[poly.verts[(i + 1) % poly.vertCount] * 3];
                dbg.line({v0[0], v0[1] + 0.04, v0[2]}, {v1[0], v1[1] + 0.04, v1[2]},
                         {0.18, 0.85, 0.92}, 0.78f, false);
            }
        }
    }
}

bool NavMesh::saveBinary(const std::filesystem::path &path) const {
    if (!valid() || path.empty())
        return false;

    const dtNavMesh *nm = impl_->navMesh;
    const dtNavMeshParams *params = nm->getParams();
    if (!params)
        return false;

    std::vector<const dtMeshTile *> tiles;
    for (int i = 0; i < nm->getMaxTiles(); ++i) {
        const dtMeshTile *tile = nm->getTile(i);
        if (tile && tile->header && tile->data && tile->dataSize > 0)
            tiles.push_back(tile);
    }
    if (tiles.empty())
        return false;

    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);

    std::filesystem::path tmpPath = path;
    tmpPath += ".tmp";

    {
        std::ofstream os(tmpPath, std::ios::binary | std::ios::trunc);
        if (!os.is_open())
            return false;

        os.write(kSosNavMagic, sizeof(kSosNavMagic));
        if (!os.good() || !writePod(os, kSosNavVersion))
            return false;

        if (!writePod(os, impl_->settings.cellSize) ||
            !writePod(os, impl_->settings.cellHeight) ||
            !writePod(os, impl_->settings.agentHeight) ||
            !writePod(os, impl_->settings.agentRadius) ||
            !writePod(os, impl_->settings.agentMaxClimb) ||
            !writePod(os, impl_->settings.agentMaxSlopeDeg)) {
            return false;
        }

        const std::int32_t maxTiles = std::int32_t(params->maxTiles);
        const std::int32_t maxPolys = std::int32_t(params->maxPolys);
        if (!writePod(os, params->orig[0]) || !writePod(os, params->orig[1]) ||
            !writePod(os, params->orig[2]) || !writePod(os, params->tileWidth) ||
            !writePod(os, params->tileHeight) || !writePod(os, maxTiles) ||
            !writePod(os, maxPolys)) {
            return false;
        }

        const std::uint32_t tileCount = std::uint32_t(tiles.size());
        if (!writePod(os, tileCount))
            return false;

        for (const dtMeshTile *tile : tiles) {
            const std::uint32_t dataSize = std::uint32_t(tile->dataSize);
            if (!writePod(os, dataSize))
                return false;
            os.write(reinterpret_cast<const char *>(tile->data), std::streamsize(dataSize));
            if (!os.good())
                return false;
        }
        os.flush();
        if (!os.good())
            return false;
    }

    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
}

std::shared_ptr<NavMesh> NavMesh::loadBinary(const std::filesystem::path &path) {
    if (path.empty())
        return nullptr;

    std::error_code ec;
    const std::uint64_t fileSize = std::filesystem::file_size(path, ec);
    if (ec || fileSize < sizeof(kSosNavMagic) + sizeof(std::uint32_t))
        return nullptr;

    std::ifstream is(path, std::ios::binary);
    if (!is.is_open())
        return nullptr;

    char magic[sizeof(kSosNavMagic)]{};
    is.read(magic, sizeof(magic));
    if (!is.good() || std::memcmp(magic, kSosNavMagic, sizeof(kSosNavMagic)) != 0)
        return nullptr;

    std::uint32_t version = 0;
    if (!readPod(is, version) || version != kSosNavVersion)
        return nullptr;

    NavMeshSettings settings{};
    if (!readPod(is, settings.cellSize) || !readPod(is, settings.cellHeight) ||
        !readPod(is, settings.agentHeight) || !readPod(is, settings.agentRadius) ||
        !readPod(is, settings.agentMaxClimb) || !readPod(is, settings.agentMaxSlopeDeg)) {
        return nullptr;
    }
    if (!validSettings(settings))
        return nullptr;

    dtNavMeshParams params{};
    std::int32_t maxTiles = 0;
    std::int32_t maxPolys = 0;
    if (!readPod(is, params.orig[0]) || !readPod(is, params.orig[1]) ||
        !readPod(is, params.orig[2]) || !readPod(is, params.tileWidth) ||
        !readPod(is, params.tileHeight) || !readPod(is, maxTiles) ||
        !readPod(is, maxPolys)) {
        return nullptr;
    }
    if (!std::isfinite(params.orig[0]) || !std::isfinite(params.orig[1]) ||
        !std::isfinite(params.orig[2]) || !std::isfinite(params.tileWidth) ||
        !std::isfinite(params.tileHeight) || params.tileWidth < 0.f || params.tileHeight < 0.f ||
        maxTiles <= 0 || maxTiles > 65536 || maxPolys <= 0 || maxPolys > 65536) {
        return nullptr;
    }
    params.maxTiles = int(maxTiles);
    params.maxPolys = int(maxPolys);

    std::uint32_t tileCount = 0;
    if (!readPod(is, tileCount) || tileCount == 0 || tileCount > std::uint32_t(maxTiles))
        return nullptr;

    dtNavMesh *nm = dtAllocNavMesh();
    if (!nm || dtStatusFailed(nm->init(&params))) {
        if (nm)
            dtFreeNavMesh(nm);
        return nullptr;
    }

    auto align4 = [](std::uint64_t n) -> std::uint64_t { return (n + 3ull) & ~3ull; };

    for (std::uint32_t i = 0; i < tileCount; ++i) {
        std::uint32_t dataSize = 0;
        if (!readPod(is, dataSize)) {
            dtFreeNavMesh(nm);
            return nullptr;
        }
        const std::streamoff curPos = is.tellg();
        if (curPos < 0 || std::uint64_t(curPos) > fileSize) {
            dtFreeNavMesh(nm);
            return nullptr;
        }
        const std::uint64_t remaining = fileSize - std::uint64_t(curPos);
        if (dataSize < sizeof(dtMeshHeader) || std::uint64_t(dataSize) > remaining ||
            dataSize > 64u * 1024u * 1024u) {
            dtFreeNavMesh(nm);
            return nullptr;
        }

        auto *tileData = static_cast<unsigned char *>(dtAlloc(int(dataSize), DT_ALLOC_PERM));
        if (!tileData) {
            dtFreeNavMesh(nm);
            return nullptr;
        }
        is.read(reinterpret_cast<char *>(tileData), std::streamsize(dataSize));
        if (!is.good()) {
            dtFree(tileData);
            dtFreeNavMesh(nm);
            return nullptr;
        }

        const auto *hdr = reinterpret_cast<const dtMeshHeader *>(tileData);
        if (hdr->magic != DT_NAVMESH_MAGIC || hdr->version != DT_NAVMESH_VERSION ||
            hdr->vertCount < 0 || hdr->polyCount < 0 || hdr->maxLinkCount <= 0 ||
            hdr->detailMeshCount < 0 || hdr->detailVertCount < 0 || hdr->detailTriCount < 0 ||
            hdr->bvNodeCount < 0 || hdr->offMeshConCount < 0) {
            dtFree(tileData);
            dtFreeNavMesh(nm);
            return nullptr;
        }
        const std::uint64_t expectedSize =
            align4(sizeof(dtMeshHeader)) +
            align4(sizeof(float) * 3ull * std::uint64_t(hdr->vertCount)) +
            align4(sizeof(dtPoly) * std::uint64_t(hdr->polyCount)) +
            align4(sizeof(dtLink) * std::uint64_t(hdr->maxLinkCount)) +
            align4(sizeof(dtPolyDetail) * std::uint64_t(hdr->detailMeshCount)) +
            align4(sizeof(float) * 3ull * std::uint64_t(hdr->detailVertCount)) +
            align4(sizeof(unsigned char) * 4ull * std::uint64_t(hdr->detailTriCount)) +
            align4(sizeof(dtBVNode) * std::uint64_t(hdr->bvNodeCount)) +
            align4(sizeof(dtOffMeshConnection) * std::uint64_t(hdr->offMeshConCount));
        if (expectedSize > std::uint64_t(dataSize)) {
            dtFree(tileData);
            dtFreeNavMesh(nm);
            return nullptr;
        }

        if (dtStatusFailed(nm->addTile(tileData, int(dataSize), DT_TILE_FREE_DATA, 0, nullptr))) {
            dtFree(tileData);
            dtFreeNavMesh(nm);
            return nullptr;
        }
    }

    auto out = std::make_shared<NavMesh>();
    if (!out->impl_->initFrom(nm, settings))
        return nullptr;
    return out;
}

} // namespace sos
