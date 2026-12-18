#include "ai/NavMesh.hpp"
#include "ai/NavAgentComponent.hpp"
#include "scene/Components.hpp"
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
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace sos {

struct NavMesh::Impl {
    dtNavMesh *navMesh = nullptr;
    dtNavMeshQuery *navQuery = nullptr;
    dtCrowd *crowd = nullptr;
    NavMeshSettings settings{};
    std::unordered_map<std::uint64_t, int> entityToAgent;

    ~Impl() {
        if (crowd) dtFreeCrowd(crowd);
        if (navQuery) dtFreeNavMeshQuery(navQuery);
        if (navMesh) dtFreeNavMesh(navMesh);
    }
};

NavMesh::NavMesh() : impl_(std::make_unique<Impl>()) {}
NavMesh::~NavMesh() = default;

bool NavMesh::valid() const { return impl_ && impl_->navMesh != nullptr; }

std::shared_ptr<NavMesh> NavMesh::bakeFromScene(const Scene &scene,
                                                const NavMeshSettings &settings) {
    std::vector<float> verts;
    std::vector<int> tris;

    auto pushTri = [&](const Vec3 &a, const Vec3 &b, const Vec3 &c) {
        int base = int(verts.size() / 3);
        verts.push_back(a.x); verts.push_back(a.y); verts.push_back(a.z);
        verts.push_back(b.x); verts.push_back(b.y); verts.push_back(b.z);
        verts.push_back(c.x); verts.push_back(c.y); verts.push_back(c.z);
        tris.push_back(base);
        tris.push_back(base + 1);
        tris.push_back(base + 2);
    };

    for (const auto &ce : scene.entities()) {
        if (!ce.active())
            continue;
        const auto *rb = ce.tryGet<RigidBodyComponent>();
        if (rb && rb->motion != MotionType::Static)
            continue;

        WorldTransform wt = scene.worldTransform(ce, false);

        if (const auto *mc = ce.tryGet<MeshComponent>(); mc && mc->asset && !mc->asset->empty()) {
            const auto &mv = *mc->asset;
            int base = int(verts.size() / 3);
            verts.reserve(verts.size() + mv.size() * 3);
            for (const auto &v : mv) {
                Vec3 wp = wt.transformPoint(Vec3(v.x, v.y, v.z));
                verts.push_back(wp.x);
                verts.push_back(wp.y);
                verts.push_back(wp.z);
            }
            for (std::size_t i = 0; i + 2 < mv.size(); i += 3) {
                tris.push_back(base + int(i));
                tris.push_back(base + int(i + 1));
                tris.push_back(base + int(i + 2));
            }
        }

        if (const auto *tc = ce.tryGet<TerrainComponent>(); tc && tc->asset) {
            const TerrainAsset &ta = *tc->asset;
            if (ta.width >= 2 && ta.height >= 2) {
                float halfW = float(ta.width - 1) * ta.cellSize * 0.5f;
                float halfH = float(ta.height - 1) * ta.cellSize * 0.5f;
                for (int z = 0; z + 1 < ta.height; ++z) {
                    for (int x = 0; x + 1 < ta.width; ++x) {
                        if (ta.isHoleSample(x, z) || ta.isHoleSample(x + 1, z) ||
                            ta.isHoleSample(x, z + 1) || ta.isHoleSample(x + 1, z + 1)) {
                            continue;
                        }
                        float h00 = ta.heights[std::size_t(z) * ta.width + std::size_t(x)];
                        float h10 = ta.heights[std::size_t(z) * ta.width + std::size_t(x + 1)];
                        float h01 = ta.heights[std::size_t(z + 1) * ta.width + std::size_t(x)];
                        float h11 = ta.heights[std::size_t(z + 1) * ta.width + std::size_t(x + 1)];
                        Vec3 p00 = wt.position + Vec3(float(x) * ta.cellSize - halfW, h00,
                                                      float(z) * ta.cellSize - halfH);
                        Vec3 p10 = wt.position + Vec3(float(x + 1) * ta.cellSize - halfW, h10,
                                                      float(z) * ta.cellSize - halfH);
                        Vec3 p01 = wt.position + Vec3(float(x) * ta.cellSize - halfW, h01,
                                                      float(z + 1) * ta.cellSize - halfH);
                        Vec3 p11 = wt.position + Vec3(float(x + 1) * ta.cellSize - halfW, h11,
                                                      float(z + 1) * ta.cellSize - halfH);
                        pushTri(p00, p01, p11);
                        pushTri(p00, p11, p10);
                    }
                }
            }
        }
    }

    if (verts.empty() || tris.empty())
        return nullptr;

    const int nverts = int(verts.size() / 3);
    const int ntris = int(tris.size() / 3);

    rcConfig cfg{};
    cfg.cs = settings.cellSize;
    cfg.ch = settings.cellHeight;
    cfg.walkableSlopeAngle = settings.agentMaxSlopeDeg;
    cfg.walkableHeight = int(std::ceil(settings.agentHeight / cfg.ch));
    cfg.walkableClimb = int(std::floor(settings.agentMaxClimb / cfg.ch));
    cfg.walkableRadius = int(std::ceil(settings.agentRadius / cfg.cs));
    cfg.maxEdgeLen = int(12.f / cfg.cs);
    cfg.maxSimplificationError = 1.3f;
    cfg.minRegionArea = 8 * 8;
    cfg.mergeRegionArea = 20 * 20;
    cfg.maxVertsPerPoly = 6;
    cfg.detailSampleDist = 6.f * cfg.cs;
    cfg.detailSampleMaxError = 1.f * cfg.ch;

    rcCalcBounds(verts.data(), nverts, cfg.bmin, cfg.bmax);
    cfg.bmin[0] -= cfg.cs; cfg.bmin[1] -= cfg.ch; cfg.bmin[2] -= cfg.cs;
    cfg.bmax[0] += cfg.cs; cfg.bmax[1] += cfg.ch * 4.f; cfg.bmax[2] += cfg.cs;
    rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

    rcContext ctx(false);
    rcHeightfield *hf = rcAllocHeightfield();
    if (!hf || !rcCreateHeightfield(&ctx, *hf, cfg.width, cfg.height, cfg.bmin, cfg.bmax,
                                    cfg.cs, cfg.ch)) {
        if (hf) rcFreeHeightField(hf);
        return nullptr;
    }

    std::vector<unsigned char> triAreas(std::size_t(ntris), 0);
    rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, verts.data(), nverts, tris.data(),
                            ntris, triAreas.data());
    if (!rcRasterizeTriangles(&ctx, verts.data(), nverts, tris.data(), triAreas.data(), ntris,
                              *hf, cfg.walkableClimb)) {
        rcFreeHeightField(hf);
        return nullptr;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *hf);
    rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf);
    rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *hf);

    rcCompactHeightfield *chf = rcAllocCompactHeightfield();
    if (!chf || !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *hf,
                                           *chf)) {
        rcFreeHeightField(hf);
        if (chf) rcFreeCompactHeightfield(chf);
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
    if (!cset || !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset)) {
        rcFreeCompactHeightfield(chf);
        if (cset) rcFreeContourSet(cset);
        return nullptr;
    }

    rcPolyMesh *pmesh = rcAllocPolyMesh();
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh)) {
        rcFreeCompactHeightfield(chf);
        rcFreeContourSet(cset);
        if (pmesh) rcFreePolyMesh(pmesh);
        return nullptr;
    }

    rcPolyMeshDetail *dmesh = rcAllocPolyMeshDetail();
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist,
                                         cfg.detailSampleMaxError, *dmesh)) {
        rcFreeCompactHeightfield(chf);
        rcFreeContourSet(cset);
        rcFreePolyMesh(pmesh);
        if (dmesh) rcFreePolyMeshDetail(dmesh);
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
        if (nm) dtFreeNavMesh(nm);
        return nullptr;
    }

    dtNavMeshQuery *nq = dtAllocNavMeshQuery();
    if (!nq || dtStatusFailed(nq->init(nm, 2048))) {
        dtFreeNavMesh(nm);
        if (nq) dtFreeNavMeshQuery(nq);
        return nullptr;
    }

    dtCrowd *cr = dtAllocCrowd();
    if (!cr || !cr->init(128, settings.agentRadius, nm)) {
        dtFreeNavMeshQuery(nq);
        dtFreeNavMesh(nm);
        if (cr) dtFreeCrowd(cr);
        return nullptr;
    }

    auto out = std::make_shared<NavMesh>();
    out->impl_->navMesh = nm;
    out->impl_->navQuery = nq;
    out->impl_->crowd = cr;
    out->impl_->settings = settings;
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
    if (!valid() || !impl_->crowd || dt <= 0.0)
        return;

    dtCrowd *cr = impl_->crowd;
    for (const auto &ce : scene.entities()) {
        Entity e = ce;
        auto *na = e.tryGet<NavAgentComponent>();
        if (!na || !e.active())
            continue;
        if (na->crowdAgentIdx < 0) {
            dtCrowdAgentParams ap{};
            ap.radius = na->radius;
            ap.height = na->height;
            ap.maxAcceleration = na->maxAcceleration;
            ap.maxSpeed = na->maxSpeed;
            ap.collisionQueryRange = na->radius * 12.f;
            ap.pathOptimizationRange = na->radius * 30.f;
            ap.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                             DT_CROWD_OPTIMIZE_TOPO | DT_CROWD_OBSTACLE_AVOIDANCE;
            ap.obstacleAvoidanceType = 3;
            const Vec3 &p = e.transform().position;
            const float pos[3] = {p.x, p.y, p.z};
            na->crowdAgentIdx = cr->addAgent(pos, &ap);
        }
        if (na->crowdAgentIdx >= 0 && na->hasTarget) {
            const float ext[3] = {2.f, 4.f, 2.f};
            const float tPos[3] = {na->target.x, na->target.y, na->target.z};
            dtPolyRef tRef = 0;
            float tPt[3]{};
            impl_->navQuery->findNearestPoly(tPos, ext, cr->getFilter(0), &tRef, tPt);
            if (tRef)
                cr->requestMoveTarget(na->crowdAgentIdx, tRef, tPt);
        }
    }

    cr->update(float(dt), nullptr);

    for (const auto &ce : scene.entities()) {
        Entity e = ce;
        auto *na = e.tryGet<NavAgentComponent>();
        if (!na || na->crowdAgentIdx < 0)
            continue;
        const dtCrowdAgent *ag = cr->getAgent(na->crowdAgentIdx);
        if (ag && ag->active)
            e.transform().position = Vec3(ag->npos[0], ag->npos[1], ag->npos[2]);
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

} // namespace sos
