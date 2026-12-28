#include "editor/ViewportPicker.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace sos::editor {
namespace {

bool raySlabAabb(Vec3 orig, Vec3 dir, Vec3 lo, Vec3 hi, double maxT, double &outT) {
    double tMin = 0.0;
    double tMax = maxT;
    auto slab = [&](double o, double d, double mn, double mx) {
        if (std::abs(d) < 1e-12)
            return o >= mn && o <= mx;
        double inv = 1.0 / d;
        double t0 = (mn - o) * inv;
        double t1 = (mx - o) * inv;
        if (t0 > t1)
            std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        return tMin <= tMax;
    };
    if (!slab(orig.x, dir.x, lo.x, hi.x) || !slab(orig.y, dir.y, lo.y, hi.y) ||
        !slab(orig.z, dir.z, lo.z, hi.z))
        return false;
    outT = tMin;
    return true;
}

bool rayTriangleDoubleSided(Vec3 orig, Vec3 dir, Vec3 a, Vec3 b, Vec3 c, double maxT,
                            double &outT) {
    Vec3 ab = b - a;
    Vec3 ac = c - a;
    Vec3 p = cross(dir, ac);
    double det = dot(ab, p);
    if (std::abs(det) < 1e-10)
        return false;
    double invDet = 1.0 / det;
    Vec3 tvec = orig - a;
    double u = dot(tvec, p) * invDet;
    if (u < 0.0 || u > 1.0)
        return false;
    Vec3 q = cross(tvec, ab);
    double v = dot(dir, q) * invDet;
    if (v < 0.0 || u + v > 1.0)
        return false;
    double t = dot(ac, q) * invDet;
    if (t < 0.0 || t >= maxT)
        return false;
    outT = t;
    return true;
}

bool isHelperIconEntity(const Entity &e) {
    if (e.has<PointLightComponent>() || e.has<ReflectionProbeComponent>() ||
        e.has<AudioSourceComponent>() || e.has<ParticleEmitterComponent>() ||
        e.has<TrailComponent>())
        return true;
    return !e.has<MeshComponent>() && !e.has<SkinnedMeshComponent>() &&
           !e.has<InstancedMeshComponent>() && !e.has<GltfModelComponent>() &&
           !e.has<CharacterControllerComponent>() && !e.has<TerrainComponent>();
}

std::pair<Vec3, Vec3> padLocalAabb(Vec3 lo, Vec3 hi) {
    constexpr float kMinPad = 1e-3f;
    if (hi.x - lo.x < kMinPad) { lo.x -= kMinPad; hi.x += kMinPad; }
    if (hi.y - lo.y < kMinPad) { lo.y -= kMinPad; hi.y += kMinPad; }
    if (hi.z - lo.z < kMinPad) { lo.z -= kMinPad; hi.z += kMinPad; }
    return {lo, hi};
}

} // namespace

std::pair<Vec3, Vec3> ViewportPicker::meshLocalBounds(const Mesh &mesh) const {
    auto it = localAabbCache_.find(&mesh);
    if (it != localAabbCache_.end())
        return it->second;
    if (mesh.empty())
        return {{-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}};
    Vec3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
    for (const auto &v : mesh) {
        lo.x = std::min(lo.x, v.x);
        lo.y = std::min(lo.y, v.y);
        lo.z = std::min(lo.z, v.z);
        hi.x = std::max(hi.x, v.x);
        hi.y = std::max(hi.y, v.y);
        hi.z = std::max(hi.z, v.z);
    }
    auto padded = padLocalAabb(lo, hi);
    localAabbCache_.emplace(&mesh, padded);
    return padded;
}

std::pair<Vec3, Vec3> ViewportPicker::gltfLocalBounds(const std::string &path) const {
    static constexpr std::pair<Vec3, Vec3> kFallback{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
    if (path.empty())
        return kFallback;
    if (auto it = gltfAabbCache_.find(path); it != gltfAabbCache_.end())
        return it->second;

    std::pair<Vec3, Vec3> bounds = kFallback;
    // Note: Wave B2 can swap in extractGltfGeometry bounds here directly.
    if (auto res = ModelLoader::loadGltf(AssetPaths::utf8ToPath(path)); res && res.value) {
        const Vec3 &bMin = res.value->boundsMin;
        const Vec3 &bMax = res.value->boundsMax;
        if (bMax.x > bMin.x || bMax.y > bMin.y || bMax.z > bMin.z)
            bounds = padLocalAabb(bMin, bMax);
    }
    gltfAabbCache_.emplace(path, bounds);
    return bounds;
}

PickResult ViewportPicker::pick(const Scene &scene, const EditorCamera &cam, double localX,
                                double localY, const FrameSize &vpFrame) const {
    Ray r = cam.screenToWorldRay(localX, localY, vpFrame);
    constexpr double kInf = std::numeric_limits<double>::infinity();

    std::uint64_t bestMeshId = 0;
    double bestMeshT = kInf;

    std::uint64_t bestIconId = 0;
    double bestIconDepth = kInf;
    constexpr float kIconRadiusPx = 15.f;

    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        WorldTransform wt = scene.worldTransform(e, false);

        if (isHelperIconEntity(e)) {
            auto sp = cam.worldToScreen(wt.position, vpFrame);
            if (sp.visible) {
                float dx = float(localX) - sp.x;
                float dy = float(localY) - sp.y;
                if (dx * dx + dy * dy <= kIconRadiusPx * kIconRadiusPx &&
                    double(sp.depth) < bestIconDepth) {
                    bestIconDepth = double(sp.depth);
                    bestIconId = e.uuid();
                }
            }
        }

        if (const auto *mp = e.tryGet<MeshComponent>();
            mp && mp->visible && mp->asset && !mp->asset->empty()) {
            const Mesh &m = *mp->asset;
            auto [lo, hi] = meshLocalBounds(m);
            Mat4 inv = inverseAffine(wt.toMat4());
            // Do NOT normalize dirL so parametric t equals exact world-space distance.
            Vec3 origL = transformPoint(inv, r.origin);
            Vec3 dirL = transformVector(inv, r.direction);
            if (e.has<SkinnedMeshComponent>()) {
                Vec3 mid = (lo + hi) * 0.5f;
                Vec3 half = (hi - lo) * float(0.5 * 1.75);
                double boxT = 0.0;
                if (raySlabAabb(origL, dirL, mid - half, mid + half, bestMeshT, boxT)) {
                    bestMeshT = boxT;
                    bestMeshId = e.uuid();
                }
            } else {
                double boxT = 0.0;
                if (raySlabAabb(origL, dirL, lo, hi, bestMeshT, boxT)) {
                    for (std::size_t i = 0; i + 2 < m.size(); i += 3) {
                        Vec3 a{m[i].x, m[i].y, m[i].z};
                        Vec3 b{m[i + 1].x, m[i + 1].y, m[i + 1].z};
                        Vec3 c{m[i + 2].x, m[i + 2].y, m[i + 2].z};
                        double hitT = 0.0;
                        if (rayTriangleDoubleSided(origL, dirL, a, b, c, bestMeshT, hitT)) {
                            bestMeshT = hitT;
                            bestMeshId = e.uuid();
                        }
                    }
                }
            }
        } else if (const auto *gm = e.tryGet<GltfModelComponent>()) {
            auto [lo, hi] = gltfLocalBounds(gm->path);
            Mat4 inv = inverseAffine(wt.toMat4());
            Vec3 origL = transformPoint(inv, r.origin);
            Vec3 dirL = transformVector(inv, r.direction);
            double boxT = 0.0;
            if (raySlabAabb(origL, dirL, lo, hi, bestMeshT, boxT)) {
                bestMeshT = boxT;
                bestMeshId = e.uuid();
            }
        } else if (const auto *cc = e.tryGet<CharacterControllerComponent>()) {
            const float rad = std::max(0.05f, cc->radius);
            const float ht = std::max(rad * 2.f, cc->height);
            Vec3 lo{-rad, 0.0f, -rad};
            Vec3 hi{rad, ht, rad};
            Mat4 inv = inverseAffine(wt.toMat4());
            Vec3 origL = transformPoint(inv, r.origin);
            Vec3 dirL = transformVector(inv, r.direction);
            double boxT = 0.0;
            if (raySlabAabb(origL, dirL, lo, hi, bestMeshT, boxT)) {
                bestMeshT = boxT;
                bestMeshId = e.uuid();
            }
        }

        if (const auto *tc = e.tryGet<TerrainComponent>();
            tc && tc->visible && tc->asset && tc->asset->valid()) {
            Ray localRay{r.origin - wt.position, r.direction};
            if (auto h = tc->asset->raycastLocal(localRay, bestMeshT)) {
                if (h->distance < bestMeshT) {
                    bestMeshT = h->distance;
                    bestMeshId = e.uuid();
                }
            }
        }

        if (const auto *imp = e.tryGet<InstancedMeshComponent>();
            imp && imp->visible && imp->asset && !imp->asset->empty()) {
            auto [lo, hi] = meshLocalBounds(*imp->asset);
            for (const auto &inst : imp->instances) {
                TransformComponent tc;
                tc.position = inst.position;
                tc.rotation = inst.rotation;
                tc.scale = inst.scale;
                WorldTransform iwt = WorldTransform::compose(wt, tc.toWorld());
                Mat4 inv = inverseAffine(iwt.toMat4());
                Vec3 origL = transformPoint(inv, r.origin);
                Vec3 dirL = transformVector(inv, r.direction);
                double boxT = 0.0;
                if (raySlabAabb(origL, dirL, lo, hi, bestMeshT, boxT)) {
                    bestMeshT = boxT;
                    bestMeshId = e.uuid();
                }
            }
        }
    }

    if (bestIconId != 0 && (bestMeshId == 0 || bestIconDepth <= bestMeshT + 2.0))
        return {bestIconId, bestIconDepth, true};
    if (bestMeshId != 0)
        return {bestMeshId, bestMeshT, false};
    return {};
}

} // namespace sos::editor
