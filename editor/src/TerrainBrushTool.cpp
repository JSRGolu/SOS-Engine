#include "editor/TerrainBrushTool.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>
#include <cmath>

namespace sos::editor {
namespace {

float hashNoise2D(int x, int z) {
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return float(h & 0xFFFFu) / 32767.5f - 1.f;
}

float brushWeight(float dist, float radius, float falloff) {
    if (dist >= radius || radius <= 1e-4f)
        return 0.f;
    float t = dist / radius;
    float inner = std::clamp(1.f - falloff, 0.f, 0.99f);
    if (t <= inner)
        return 1.f;
    float u = std::clamp((t - inner) / std::max(1e-4f, 1.f - inner), 0.f, 1.f);
    return (1.f - u * u) * (1.f - u * u);
}

std::array<std::uint8_t, 4> blendSplatLayer(std::array<std::uint8_t, 4> cur, int targetLayer,
                                            float amount) {
    targetLayer = std::clamp(targetLayer, 0, 3);
    amount = std::clamp(amount, 0.f, 1.f);
    float w[4] = {float(cur[0]) / 255.f, float(cur[1]) / 255.f, float(cur[2]) / 255.f,
                  float(cur[3]) / 255.f};
    for (int i = 0; i < 4; ++i)
        w[i] = w[i] * (1.f - amount) + (i == targetLayer ? amount : 0.f);
    float sum = w[0] + w[1] + w[2] + w[3];
    if (sum < 1e-5f) {
        w[targetLayer] = 1.f;
        sum = 1.f;
    }
    std::array<std::uint8_t, 4> out{};
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        out[std::size_t(i)] = std::uint8_t(std::clamp(int(std::lround((w[i] / sum) * 255.f)), 0, 255));
        total += out[std::size_t(i)];
    }
    int diff = 255 - total;
    out[std::size_t(targetLayer)] =
        std::uint8_t(std::clamp(int(out[std::size_t(targetLayer)]) + diff, 0, 255));
    return out;
}

std::unique_ptr<TerrainStrokeCommand> makeFullTerrainCommand(std::string label,
                                                             std::uint64_t entityId,
                                                             const TerrainAsset &before,
                                                             const TerrainAsset &after) {
    return std::make_unique<TerrainStrokeCommand>(
        std::move(label), entityId, 0, 0, after.width - 1, after.height - 1, 0, 0, after.width - 2,
        after.height - 2, before.heights, after.heights, before.splats, after.splats, before.holes,
        after.holes);
}

bool foliageInstancesEqual(const std::vector<MeshInstance> &a,
                           const std::vector<MeshInstance> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].position != b[i].position || a[i].rotation != b[i].rotation ||
            a[i].scale != b[i].scale || a[i].tint != b[i].tint ||
            a[i].emission != b[i].emission)
            return false;
    }
    return true;
}

Entity findFoliageEntity(const Scene &scene, std::uint64_t preferredId = 0) {
    if (preferredId != 0) {
        Entity e = scene.find(preferredId);
        if (e && e.active() && e.has<InstancedMeshComponent>())
            return e;
    }
    for (const auto &ep : scene.entities()) {
        if (ep.active() && ep.name() == "Terrain Foliage" && ep.has<InstancedMeshComponent>())
            return ep;
    }
    return Entity{};
}

} // namespace

FoliageStrokeCommand::FoliageStrokeCommand(std::string label, std::uint64_t entityId,
                                           bool createdEntity, std::string createdEntityJson,
                                           std::vector<MeshInstance> beforeInstances,
                                           std::vector<MeshInstance> afterInstances)
    : label_(std::move(label)), entityId_(entityId), createdEntity_(createdEntity),
      createdEntityJson_(std::move(createdEntityJson)),
      beforeInstances_(std::move(beforeInstances)),
      afterInstances_(std::move(afterInstances)) {}

void FoliageStrokeCommand::execute(Scene &scene) {
    if (createdEntity_) {
        if (!scene.find(entityId_) && !createdEntityJson_.empty()) {
            SceneSerializeOptions opt;
            opt.preserveIds = true;
            SceneSerializer::deserializeEntitySubtree(createdEntityJson_, scene, 0, opt);
        }
    }
    if (Entity e = scene.find(entityId_)) {
        if (auto *im = e.tryGet<InstancedMeshComponent>()) {
            im->instances = afterInstances_;
            im->dirty = true;
        }
    }
}

void FoliageStrokeCommand::undo(Scene &scene) {
    if (createdEntity_) {
        if (Entity e = scene.find(entityId_)) {
            e.destroy();
            scene.flushDestroyed();
        }
        return;
    }
    if (Entity e = scene.find(entityId_)) {
        if (auto *im = e.tryGet<InstancedMeshComponent>()) {
            im->instances = beforeInstances_;
            im->dirty = true;
        }
    }
}

TerrainStrokeCommand::TerrainStrokeCommand(std::string label, std::uint64_t entityId, int x0,
                                           int z0, int x1, int z1, int cx0, int cz0, int cx1,
                                           int cz1, std::vector<float> beforeH,
                                           std::vector<float> afterH,
                                           std::vector<std::uint8_t> beforeS,
                                           std::vector<std::uint8_t> afterS,
                                           std::vector<std::uint8_t> beforeHoles,
                                           std::vector<std::uint8_t> afterHoles)
    : label_(std::move(label)), entityId_(entityId), x0_(x0), z0_(z0), x1_(x1), z1_(z1), cx0_(cx0),
      cz0_(cz0), cx1_(cx1), cz1_(cz1), beforeH_(std::move(beforeH)), afterH_(std::move(afterH)),
      beforeS_(std::move(beforeS)), afterS_(std::move(afterS)),
      beforeHoles_(std::move(beforeHoles)), afterHoles_(std::move(afterHoles)) {}

void TerrainStrokeCommand::applyState(Scene &scene, const std::vector<float> &h,
                                      const std::vector<std::uint8_t> &s,
                                      const std::vector<std::uint8_t> &holes) const {
    Entity e = scene.find(entityId_);
    auto *terrain = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!terrain || !terrain->asset || !terrain->asset->valid())
        return;
    auto &ta = *terrain->asset;
    int rw = x1_ - x0_ + 1;
    int rh = z1_ - z0_ + 1;
    if (rw > 0 && rh > 0 && h.size() == std::size_t(rw) * std::size_t(rh) &&
        s.size() == std::size_t(rw) * std::size_t(rh) * 4u) {
        std::size_t k = 0;
        for (int z = z0_; z <= z1_; ++z) {
            for (int x = x0_; x <= x1_; ++x) {
                ta.setHeightAt(x, z, h[k]);
                ta.setSplatAt(x, z, {s[k * 4u], s[k * 4u + 1u], s[k * 4u + 2u], s[k * 4u + 3u]});
                ++k;
            }
        }
    }
    int cw = cx1_ - cx0_ + 1;
    int ch = cz1_ - cz0_ + 1;
    if (cw > 0 && ch > 0 && holes.size() == std::size_t(cw) * std::size_t(ch)) {
        std::size_t k = 0;
        for (int cz = cz0_; cz <= cz1_; ++cz)
            for (int cx = cx0_; cx <= cx1_; ++cx)
                ta.setCellHole(cx, cz, holes[k++] != 0);
    }
    ta.markDirtyRect(x0_, z0_, x1_, z1_, true);
}

Entity TerrainBrushTool::resolveActiveTerrain(const Scene &scene, std::uint64_t selectedId) {
    if (selectedId != 0) {
        Entity e = scene.find(selectedId);
        const auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
        if (e && e.active() && tc && tc->asset && tc->asset->valid())
            return e;
    }
    for (const auto &ep : scene.entities()) {
        const auto *tc = ep.tryGet<TerrainComponent>();
        if (ep.active() && tc && tc->asset && tc->asset->valid())
            return ep;
    }
    return Entity{};
}

TerrainBrushHit TerrainBrushTool::hitTest(const Scene &scene, const EditorCamera &cam, double vpX,
                                          double vpY, const FrameSize &vpFrame,
                                          std::uint64_t preferredTerrainId) {
    Ray ray = cam.screenToWorldRay(vpX, vpY, vpFrame);
    TerrainBrushHit best{};
    double bestT = 2000.0;

    auto testEntity = [&](const Entity &e) {
        const auto *tc = e.tryGet<TerrainComponent>();
        if (!e.active() || !tc || !tc->visible || !tc->asset || !tc->asset->valid())
            return;
        Vec3 tOrigin = scene.worldTransform(e, false).position;
        Ray localRay{ray.origin - tOrigin, ray.direction};
        if (auto h = tc->asset->raycastLocal(localRay, bestT)) {
            if (h->distance < bestT) {
                bestT = h->distance;
                best.hit = true;
                best.entityId = e.uuid();
                best.worldPos = h->localPoint + tOrigin;
                best.worldNormal = h->localNormal;
            }
        }
    };

    if (preferredTerrainId != 0) {
        if (Entity pe = scene.find(preferredTerrainId))
            testEntity(pe);
    }
    if (!best.hit) {
        for (const auto &ep : scene.entities())
            testEntity(ep);
    }
    return best;
}

void TerrainBrushTool::expandDirty(int x0, int z0, int x1, int z1, int w, int h) {
    x0 = std::clamp(x0, 0, w - 1);
    z0 = std::clamp(z0, 0, h - 1);
    x1 = std::clamp(x1, 0, w - 1);
    z1 = std::clamp(z1, 0, h - 1);
    if (dirtyX1_ < dirtyX0_) {
        dirtyX0_ = x0;
        dirtyZ0_ = z0;
        dirtyX1_ = x1;
        dirtyZ1_ = z1;
    } else {
        dirtyX0_ = std::min(dirtyX0_, x0);
        dirtyZ0_ = std::min(dirtyZ0_, z0);
        dirtyX1_ = std::max(dirtyX1_, x1);
        dirtyZ1_ = std::max(dirtyZ1_, z1);
    }
    int cx0 = std::clamp(x0, 0, w - 2);
    int cz0 = std::clamp(z0, 0, h - 2);
    int cx1 = std::clamp(x1, 0, w - 2);
    int cz1 = std::clamp(z1, 0, h - 2);
    if (dirtyCx1_ < dirtyCx0_) {
        dirtyCx0_ = cx0;
        dirtyCz0_ = cz0;
        dirtyCx1_ = cx1;
        dirtyCz1_ = cz1;
    } else {
        dirtyCx0_ = std::min(dirtyCx0_, cx0);
        dirtyCz0_ = std::min(dirtyCz0_, cz0);
        dirtyCx1_ = std::max(dirtyCx1_, cx1);
        dirtyCz1_ = std::max(dirtyCz1_, cz1);
    }
}

bool TerrainBrushTool::beginStroke(Scene &scene, std::uint64_t terrainEntityId,
                                   const TerrainBrushSettings &cfg) {
    Entity e = scene.find(terrainEntityId);
    const auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return false;
    const auto &ta = *tc->asset;
    stroking_ = true;
    foliageMode_ = (cfg.mode == TerrainBrushMode::FoliageScatter);
    strokeEntityId_ = terrainEntityId;
    if (foliageMode_) {
        Entity folEnt = findFoliageEntity(scene);
        if (folEnt) {
            foliageExistedBefore_ = true;
            foliageEntityId_ = folEnt.uuid();
            snapshotFoliage_ = folEnt.get<InstancedMeshComponent>().instances;
        } else {
            foliageExistedBefore_ = false;
            foliageEntityId_ = 0;
            snapshotFoliage_.clear();
        }
        snapshotH_.clear();
        snapshotS_.clear();
        snapshotHoles_.clear();
    } else {
        foliageExistedBefore_ = false;
        foliageEntityId_ = 0;
        snapshotFoliage_.clear();
        snapW_ = ta.width;
        snapH_ = ta.height;
        snapshotH_ = ta.heights;
        snapshotS_ = ta.splats;
        snapshotHoles_ = ta.holes;
    }
    dirtyX0_ = 0;
    dirtyZ0_ = 0;
    dirtyX1_ = -1;
    dirtyZ1_ = -1;
    dirtyCx0_ = 0;
    dirtyCz0_ = 0;
    dirtyCx1_ = -1;
    dirtyCz1_ = -1;

    switch (cfg.mode) {
    case TerrainBrushMode::RaiseLower: strokeLabel_ = "Sculpt Terrain"; break;
    case TerrainBrushMode::Smooth: strokeLabel_ = "Smooth Terrain"; break;
    case TerrainBrushMode::Flatten: strokeLabel_ = "Flatten Terrain"; break;
    case TerrainBrushMode::Noise: strokeLabel_ = "Noise Terrain"; break;
    case TerrainBrushMode::Hole: strokeLabel_ = "Terrain Hole"; break;
    case TerrainBrushMode::Paint: strokeLabel_ = "Paint Terrain"; break;
    case TerrainBrushMode::FoliageScatter: strokeLabel_ = "Scatter Foliage"; break;
    }
    return true;
}

void TerrainBrushTool::applyStamp(Scene &scene, std::uint64_t terrainEntityId, Vec3 worldHit,
                                  double dt, bool shiftHeld, const TerrainBrushSettings &cfg) {
    Entity e = scene.find(terrainEntityId);
    auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return;
    auto &ta = *tc->asset;
    Vec3 tOrigin = scene.worldTransform(e, false).position;

    if (cfg.mode == TerrainBrushMode::FoliageScatter) {
        // Find or create the dedicated GPU-instanced Foliage entity
        Entity folEnt;
        for (const auto &ep : scene.entities()) {
            if (ep.active() && ep.name() == "Terrain Foliage" &&
                ep.has<InstancedMeshComponent>()) {
                folEnt = ep;
                break;
            }
        }
        if (!folEnt && !shiftHeld) {
            Entity fe = scene.spawn("Terrain Foliage", {0, 0, 0});
            InstancedMeshComponent im;
            if (cfg.foliageKind == 1) {
                im.asset = PrimitiveFactory::createSphere();
                im.material = MaterialAsset::stone();
            } else if (cfg.foliageKind == 2) {
                im.asset = PrimitiveFactory::createCube();
                im.material = MaterialAsset::stone();
            } else {
                im.asset = PrimitiveFactory::createCylinder();
                im.material = MaterialAsset::grass();
            }
            fe.emplace<InstancedMeshComponent>(std::move(im));
            folEnt = fe;
        }
        auto *folInst = folEnt ? folEnt.tryGet<InstancedMeshComponent>() : nullptr;
        if (!folInst)
            return;

        auto &instances = folInst->instances;
        if (shiftHeld) {
            // Erase foliage inside brush radius
            const double rSq = double(cfg.radius) * double(cfg.radius);
            instances.erase(std::remove_if(instances.begin(), instances.end(),
                                           [&](const MeshInstance &it) {
                                               double dx = it.position.x - worldHit.x;
                                               double dz = it.position.z - worldHit.z;
                                               return dx * dx + dz * dz <= rSq;
                                           }),
                            instances.end());
            folInst->dirty = true;
            return;
        }

        auto nextRand = [&]() -> double {
            scatterRng_ ^= scatterRng_ >> 12;
            scatterRng_ ^= scatterRng_ << 25;
            scatterRng_ ^= scatterRng_ >> 27;
            return double((scatterRng_ * 0x2545F4914F6CDD1Dull) >> 11) * (1.0 / 9007199254740992.0);
        };

        const double minSpSq = double(std::max(0.25f, cfg.foliageSpacing)) *
                               double(std::max(0.25f, cfg.foliageSpacing));
        const double minNormY = std::cos(double(cfg.foliageMaxSlopeDeg) * pi / 180.0);
        const int attempts = std::clamp(int(std::ceil(cfg.strength * 8.f)), 1, 16);
        bool added = false;
        for (int a = 0; a < attempts; ++a) {
            double ang = nextRand() * 2.0 * pi;
            double rad = std::sqrt(nextRand()) * double(cfg.radius);
            double wx = worldHit.x + std::cos(ang) * rad;
            double wz = worldHit.z + std::sin(ang) * rad;
            double lx = wx - tOrigin.x;
            double lz = wz - tOrigin.z;
            if (!ta.inLocalBounds(lx, lz) || ta.isHoleAt(lx, lz))
                continue;
            Vec3 n = ta.sampleNormal(lx, lz);
            if (n.y < minNormY)
                continue;
            bool tooClose = false;
            for (const auto &ex : instances) {
                double dx = ex.position.x - wx;
                double dz = ex.position.z - wz;
                if (dx * dx + dz * dz < minSpSq) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose)
                continue;
            double wy = tOrigin.y + ta.sampleHeight(lx, lz);
            double sc = double(cfg.foliageMinScale) +
                        nextRand() * double(std::max(0.05f, cfg.foliageMaxScale - cfg.foliageMinScale));
            MeshInstance inst;
            inst.position = {wx, wy + sc * 0.45, wz};
            inst.scale = {sc * 0.55, sc * 1.15, sc * 0.55};
            inst.rotation = {0.0, nextRand() * 2.0 * pi, 0.0};
            if (cfg.foliageAlignNormal) {
                inst.rotation.x = float(std::asin(std::clamp(double(n.z), -0.7, 0.7)) * 0.5);
                inst.rotation.z = float(-std::asin(std::clamp(double(n.x), -0.7, 0.7)) * 0.5);
            }
            double shade = 0.85 + nextRand() * 0.30;
            inst.tint = {shade, shade, shade};
            instances.push_back(inst);
            added = true;
        }
        if (added)
            folInst->dirty = true;
        return;
    }

    double gx = 0.0, gz = 0.0;
    ta.localToGrid(worldHit.x - tOrigin.x, worldHit.z - tOrigin.z, gx, gz);
    const float radCells = cfg.radius / std::max(0.05f, ta.cellSize);
    int x0 = std::clamp(int(std::floor(gx - double(radCells))), 0, ta.width - 1);
    int x1 = std::clamp(int(std::ceil(gx + double(radCells))), 0, ta.width - 1);
    int z0 = std::clamp(int(std::floor(gz - double(radCells))), 0, ta.height - 1);
    int z1 = std::clamp(int(std::ceil(gz + double(radCells))), 0, ta.height - 1);
    if (x0 > x1 || z0 > z1)
        return;

    const float stepScale = float(std::clamp(dt, 0.004, 0.05)) * cfg.strength;
    bool splatChanged = false;

    if (cfg.mode == TerrainBrushMode::Hole) {
        int cx0 = std::clamp(x0, 0, ta.width - 2);
        int cx1 = std::clamp(x1, 0, ta.width - 2);
        int cz0 = std::clamp(z0, 0, ta.height - 2);
        int cz1 = std::clamp(z1, 0, ta.height - 2);
        for (int cz = cz0; cz <= cz1; ++cz) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                float dx = (float(cx) + 0.5f - float(gx)) * ta.cellSize;
                float dz = (float(cz) + 0.5f - float(gz)) * ta.cellSize;
                if (std::sqrt(dx * dx + dz * dz) <= cfg.radius)
                    ta.setCellHole(cx, cz, !shiftHeld);
            }
        }
    } else if (cfg.mode == TerrainBrushMode::Smooth) {
        std::vector<float> orig = ta.heights;
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                float dx = (float(x) - float(gx)) * ta.cellSize;
                float dz = (float(z) - float(gz)) * ta.cellSize;
                float w = brushWeight(std::sqrt(dx * dx + dz * dz), cfg.radius, cfg.falloff);
                if (w <= 0.f)
                    continue;
                float sum = 0.f;
                int cnt = 0;
                for (int oz = -1; oz <= 1; ++oz) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        int nx = std::clamp(x + ox, 0, ta.width - 1);
                        int nz = std::clamp(z + oz, 0, ta.height - 1);
                        sum += orig[std::size_t(nz) * std::size_t(ta.width) + std::size_t(nx)];
                        ++cnt;
                    }
                }
                float avg = sum / float(cnt);
                float cur = orig[std::size_t(z) * std::size_t(ta.width) + std::size_t(x)];
                float alpha = std::clamp(w * stepScale * 8.f, 0.f, 1.f);
                ta.setHeightAt(x, z, cur + (avg - cur) * alpha);
            }
        }
    } else {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                float dx = (float(x) - float(gx)) * ta.cellSize;
                float dz = (float(z) - float(gz)) * ta.cellSize;
                float w = brushWeight(std::sqrt(dx * dx + dz * dz), cfg.radius, cfg.falloff);
                if (w <= 0.f)
                    continue;
                if (cfg.mode == TerrainBrushMode::RaiseLower) {
                    float dir = shiftHeld ? -1.f : 1.f;
                    ta.setHeightAt(x, z, ta.heightAt(x, z) + dir * w * stepScale * 8.5f);
                } else if (cfg.mode == TerrainBrushMode::Flatten) {
                    float cur = ta.heightAt(x, z);
                    float targetLocal = cfg.flattenHeight - float(tOrigin.y);
                    float alpha = std::clamp(w * stepScale * 10.f, 0.f, 1.f);
                    ta.setHeightAt(x, z, cur + (targetLocal - cur) * alpha);
                } else if (cfg.mode == TerrainBrushMode::Noise) {
                    float n = hashNoise2D(x, z);
                    float dir = shiftHeld ? -1.f : 1.f;
                    ta.setHeightAt(x, z, ta.heightAt(x, z) + dir * n * w * stepScale * 5.0f);
                } else if (cfg.mode == TerrainBrushMode::Paint) {
                    int layer = shiftHeld ? 0 : cfg.paintLayer;
                    auto cur = ta.splatAt(x, z);
                    float amt = std::clamp(w * stepScale * 10.f, 0.f, 1.f);
                    ta.setSplatAt(x, z, blendSplatLayer(cur, layer, amt));
                    splatChanged = true;
                }
            }
        }
    }

    expandDirty(x0, z0, x1, z1, ta.width, ta.height);
    ta.markDirtyRect(x0, z0, x1, z1, splatChanged);
}

void TerrainBrushTool::endStroke(Scene &scene, UndoStack &undo) {
    if (!stroking_)
        return;
    stroking_ = false;
    if (foliageMode_) {
        foliageMode_ = false;
        Entity folEnt = findFoliageEntity(scene, foliageEntityId_);
        const auto *folInst = folEnt ? folEnt.tryGet<InstancedMeshComponent>() : nullptr;
        if (folEnt && folInst) {
            const bool createdNow = !foliageExistedBefore_;
            if (createdNow || !foliageInstancesEqual(snapshotFoliage_, folInst->instances)) {
                std::string createdJson =
                    createdNow ? SceneSerializer::serializeEntitySubtree(scene, folEnt.uuid())
                               : std::string{};
                undo.pushAlreadyExecuted(std::make_unique<FoliageStrokeCommand>(
                    strokeLabel_, folEnt.uuid(), createdNow, std::move(createdJson),
                    std::move(snapshotFoliage_), folInst->instances));
            }
        }
        snapshotFoliage_.clear();
        foliageEntityId_ = 0;
        foliageExistedBefore_ = false;
        return;
    }
    if (dirtyX1_ < dirtyX0_)
        return;
    Entity e = scene.find(strokeEntityId_);
    const auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return;
    const auto &ta = *tc->asset;
    if (ta.width != snapW_ || ta.height != snapH_)
        return;

    const int rw = dirtyX1_ - dirtyX0_ + 1;
    const int rh = dirtyZ1_ - dirtyZ0_ + 1;
    std::vector<float> bH, aH;
    std::vector<std::uint8_t> bS, aS;
    bH.reserve(std::size_t(rw) * std::size_t(rh));
    aH.reserve(std::size_t(rw) * std::size_t(rh));
    bS.reserve(std::size_t(rw) * std::size_t(rh) * 4u);
    aS.reserve(std::size_t(rw) * std::size_t(rh) * 4u);

    for (int z = dirtyZ0_; z <= dirtyZ1_; ++z) {
        for (int x = dirtyX0_; x <= dirtyX1_; ++x) {
            std::size_t idx = std::size_t(z) * std::size_t(ta.width) + std::size_t(x);
            bH.push_back(snapshotH_[idx]);
            aH.push_back(ta.heights[idx]);
            for (std::size_t c = 0; c < 4u; ++c) {
                bS.push_back(snapshotS_[idx * 4u + c]);
                aS.push_back(ta.splats[idx * 4u + c]);
            }
        }
    }

    const int cw = dirtyCx1_ - dirtyCx0_ + 1;
    const int ch = dirtyCz1_ - dirtyCz0_ + 1;
    std::vector<std::uint8_t> bHoles, aHoles;
    if (cw > 0 && ch > 0) {
        bHoles.reserve(std::size_t(cw) * std::size_t(ch));
        aHoles.reserve(std::size_t(cw) * std::size_t(ch));
        for (int cz = dirtyCz0_; cz <= dirtyCz1_; ++cz) {
            for (int cx = dirtyCx0_; cx <= dirtyCx1_; ++cx) {
                std::size_t cidx = std::size_t(cz) * std::size_t(ta.width - 1) + std::size_t(cx);
                bHoles.push_back(snapshotHoles_[cidx]);
                aHoles.push_back(ta.holes[cidx]);
            }
        }
    }

    if (bH != aH || bS != aS || bHoles != aHoles) {
        undo.pushAlreadyExecuted(std::make_unique<TerrainStrokeCommand>(
            strokeLabel_, strokeEntityId_, dirtyX0_, dirtyZ0_, dirtyX1_, dirtyZ1_, dirtyCx0_,
            dirtyCz0_, dirtyCx1_, dirtyCz1_, std::move(bH), std::move(aH), std::move(bS),
            std::move(aS), std::move(bHoles), std::move(aHoles)));
    }
    snapshotH_.clear();
    snapshotS_.clear();
    snapshotHoles_.clear();
}

bool TerrainBrushTool::fillLayer(Scene &scene, UndoStack &undo, std::uint64_t terrainEntityId,
                                 int layer) {
    Entity e = scene.find(terrainEntityId);
    auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return false;
    auto &ta = *tc->asset;
    TerrainAsset before = ta;
    layer = std::clamp(layer, 0, 3);
    std::array<std::uint8_t, 4> w{0, 0, 0, 0};
    w[std::size_t(layer)] = 255u;
    for (int z = 0; z < ta.height; ++z)
        for (int x = 0; x < ta.width; ++x)
            ta.setSplatAt(x, z, w);
    ta.markDirtyRect(0, 0, ta.width - 1, ta.height - 1, true);
    undo.pushAlreadyExecuted(makeFullTerrainCommand("Fill Terrain Layer", terrainEntityId, before, ta));
    return true;
}

bool TerrainBrushTool::autoPaintSlopes(Scene &scene, UndoStack &undo,
                                       std::uint64_t terrainEntityId, int cliffLayer,
                                       float slopeDegrees) {
    Entity e = scene.find(terrainEntityId);
    auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return false;
    auto &ta = *tc->asset;
    TerrainAsset before = ta;
    const double cosThresh = std::cos(double(std::clamp(slopeDegrees, 5.f, 80.f)) * pi / 180.0);
    for (int z = 0; z < ta.height; ++z) {
        for (int x = 0; x < ta.width; ++x) {
            Vec3 p = ta.gridToLocal(x, z);
            Vec3 n = ta.sampleNormal(p.x, p.z);
            if (n.y < cosThresh) {
                float blend = float(std::clamp((cosThresh - n.y) * 5.0, 0.25, 1.0));
                ta.setSplatAt(x, z, blendSplatLayer(ta.splatAt(x, z), cliffLayer, blend));
            }
        }
    }
    ta.markDirtyRect(0, 0, ta.width - 1, ta.height - 1, true);
    undo.pushAlreadyExecuted(
        makeFullTerrainCommand("Auto-Paint Slopes", terrainEntityId, before, ta));
    return true;
}

bool TerrainBrushTool::autoPaintAltitude(Scene &scene, UndoStack &undo,
                                         std::uint64_t terrainEntityId, int lowLayer, int highLayer,
                                         float splitY) {
    Entity e = scene.find(terrainEntityId);
    auto *tc = e ? e.tryGet<TerrainComponent>() : nullptr;
    if (!tc || !tc->asset || !tc->asset->valid())
        return false;
    auto &ta = *tc->asset;
    TerrainAsset before = ta;
    for (int z = 0; z < ta.height; ++z) {
        for (int x = 0; x < ta.width; ++x) {
            float y = ta.heightAt(x, z);
            float t = std::clamp((y - (splitY - 1.5f)) / 3.0f, 0.f, 1.f);
            auto cur = ta.splatAt(x, z);
            cur = blendSplatLayer(cur, lowLayer, 1.f - t);
            cur = blendSplatLayer(cur, highLayer, t);
            ta.setSplatAt(x, z, cur);
        }
    }
    ta.markDirtyRect(0, 0, ta.width - 1, ta.height - 1, true);
    undo.pushAlreadyExecuted(
        makeFullTerrainCommand("Auto-Paint Altitude", terrainEntityId, before, ta));
    return true;
}

std::uint64_t TerrainBrushTool::spawnWaterPlane(Scene &scene, UndoStack &undo, EditorState &state,
                                                float waterY, float size) {
    Entity e = scene.spawn("Water Plane", {0.0, double(waterY), 0.0});
    e.transform().scale = {double(size), 1.0, double(size)};
    MeshComponent mc;
    mc.asset = PrimitiveFactory::createPlane();
    mc.sourceTag = "plane";
    mc.material = MaterialAsset::water();
    mc.castsShadow = false;
    e.emplace<MeshComponent>(std::move(mc));

    std::uint64_t id = e.uuid();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, id);
    if (state.mode == EditorMode::Edit) {
        undo.pushAlreadyExecuted(
            std::make_unique<CreateEntityCommand>("Create Water Plane", std::move(sub), id, 0));
    }
    state.selectedId = id;
    return id;
}

void TerrainBrushTool::emitBrushRing(DebugDraw &dbg, const TerrainAsset &ta, Vec3 terrainOrigin,
                                     Vec3 worldHit, const TerrainBrushSettings &cfg) {
    auto drawRing = [&](float r, Vec3 col, float alpha) {
        if (r <= 0.05f)
            return;
        constexpr int kSegs = 40;
        Vec3 prev{};
        for (int i = 0; i <= kSegs; ++i) {
            double ang = (double(i) / double(kSegs)) * 2.0 * pi;
            double wx = worldHit.x + std::cos(ang) * double(r);
            double wz = worldHit.z + std::sin(ang) * double(r);
            double wy = terrainOrigin.y + ta.sampleHeight(wx - terrainOrigin.x, wz - terrainOrigin.z) +
                        0.08;
            Vec3 cur{wx, wy, wz};
            if (i > 0)
                dbg.line(prev, cur, col, alpha, true);
            prev = cur;
        }
    };

    Vec3 outerCol = (cfg.mode == TerrainBrushMode::Paint)
                        ? Vec3{0.34, 0.88, 0.96}
                        : ((cfg.mode == TerrainBrushMode::Hole)
                               ? Vec3{0.96, 0.30, 0.28}
                               : ((cfg.mode == TerrainBrushMode::FoliageScatter)
                                      ? Vec3{0.32, 0.92, 0.48}
                                      : Vec3{0.98, 0.78, 0.26}));
    drawRing(cfg.radius, outerCol, 0.95f);
    float innerR = cfg.radius * std::clamp(1.f - cfg.falloff, 0.05f, 0.95f);
    drawRing(innerR, outerCol, 0.45f);
    dbg.line(worldHit, worldHit + Vec3{0, 1.2, 0}, outerCol, 0.85f, true);
}

} // namespace sos::editor
