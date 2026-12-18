#include "editor/DebugVisualizer.hpp"
#include <algorithm>
#include <cmath>

namespace sos::editor {
namespace {

void drawWireSphere(DebugDraw &dbg, Vec3 center, double r, Vec3 col, float alpha, bool xRay) {
    if (r <= 1e-4)
        return;
    dbg.wireCircle(center, {1, 0, 0}, {0, 0, 1}, r, 24, col, alpha, xRay);
    dbg.wireCircle(center, {1, 0, 0}, {0, 1, 0}, r, 24, col, alpha, xRay);
    dbg.wireCircle(center, {0, 0, 1}, {0, 1, 0}, r, 24, col, alpha, xRay);
}

void drawWireCapsule(DebugDraw &dbg, Vec3 center, double r, double seg, Vec3 col, float alpha,
                     bool xRay) {
    Vec3 top = center + Vec3{0, seg, 0};
    Vec3 bot = center - Vec3{0, seg, 0};
    dbg.wireCircle(top, {1, 0, 0}, {0, 0, 1}, r, 20, col, alpha, xRay);
    dbg.wireCircle(bot, {1, 0, 0}, {0, 0, 1}, r, 20, col, alpha, xRay);
    dbg.line(top + Vec3{r, 0, 0}, bot + Vec3{r, 0, 0}, col, alpha, xRay);
    dbg.line(top - Vec3{r, 0, 0}, bot - Vec3{r, 0, 0}, col, alpha, xRay);
    dbg.line(top + Vec3{0, 0, r}, bot + Vec3{0, 0, r}, col, alpha, xRay);
    dbg.line(top - Vec3{0, 0, r}, bot - Vec3{0, 0, r}, col, alpha, xRay);
    dbg.wireCircle(top, {1, 0, 0}, {0, 1, 0}, r, 16, col, alpha * 0.7f, xRay);
    dbg.wireCircle(bot, {1, 0, 0}, {0, 1, 0}, r, 16, col, alpha * 0.7f, xRay);
}

void drawSpotCone(DebugDraw &dbg, Vec3 apex, Vec3 dir, double range, float outerCos, Vec3 col,
                  float alpha) {
    Vec3 d = unit(dir, {0, -1, 0});
    Vec3 up = std::abs(d.y) > 0.95 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    Vec3 rx = unit(cross(up, d));
    Vec3 ry = cross(d, rx);
    double cosA = std::clamp(double(outerCos), 0.05, 0.999);
    double sinA = std::sqrt(std::max(0.0, 1.0 - cosA * cosA));
    double baseDist = range * cosA;
    double baseRad = range * sinA;
    Vec3 baseCenter = apex + d * float(baseDist);
    dbg.wireCircle(baseCenter, rx, ry, baseRad, 24, col, alpha, false);
    for (int i = 0; i < 4; ++i) {
        double a = double(i) * (pi * 0.5);
        Vec3 rim = baseCenter + (rx * float(std::cos(a)) + ry * float(std::sin(a))) * float(baseRad);
        dbg.line(apex, rim, col, alpha, false);
    }
}

void drawCameraFrustum(DebugDraw &dbg, const Camera &cam, const Projection &proj, Vec3 col,
                       float alpha) {
    Vec3 fwd = cam.forward();
    Vec3 right = cam.right();
    Vec3 up = cross(right, fwd);
    const double aspect = 16.0 / 9.0;
    const double n = std::max(0.2, proj.nearPlane);
    const double f = std::min(14.0, proj.farPlane);
    const double invF = 1.0 / std::max(0.1, proj.focal);

    auto corners = [&](double dist) -> std::array<Vec3, 4> {
        double hh = dist * invF;
        double hw = hh * aspect;
        Vec3 c = cam.position + fwd * float(dist);
        return {c - right * float(hw) + up * float(hh), c + right * float(hw) + up * float(hh),
                c + right * float(hw) - up * float(hh), c - right * float(hw) - up * float(hh)};
    };
    auto nc = corners(n);
    auto fc = corners(f);
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        dbg.line(nc[std::size_t(i)], nc[std::size_t(j)], col, alpha, false);
        dbg.line(fc[std::size_t(i)], fc[std::size_t(j)], col, alpha * 0.8f, false);
        dbg.line(nc[std::size_t(i)], fc[std::size_t(i)], col, alpha * 0.9f, false);
    }
}

} // namespace

void DebugVisualizer::emit(DebugDraw &dbg, const Scene &scene, const EditorState &state,
                           const DebugOverlayFlags &flags, const NavMesh *navMesh) {
    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        const bool sel = (e.uuid() == state.selectedId);
        WorldTransform wt = scene.worldTransform(e, false);

        // 1. Physics Colliders
        if (const auto *collider = e.tryGet<ColliderComponent>();
            collider && (flags.showColliders || sel)) {
            Vec3 col = collider->isTrigger ? Vec3{0.96, 0.72, 0.22} : Vec3{0.26, 0.92, 0.54};
            float alpha = sel ? 0.92f : 0.55f;
            if (collider->shape == Shape::Box) {
                WorldTransform boxWt{};
                boxWt.position = wt.position;
                const auto &tr = e.transform();
                Quat q = tr.orientation ? *tr.orientation : eulerToQuat(tr.rotation);
                glm::mat3 m = glm::mat3_cast(glm::normalize(q));
                boxWt.col0 = m[0];
                boxWt.col1 = m[1];
                boxWt.col2 = m[2];
                dbg.wireBox(boxWt, collider->half * -1.0f, collider->half, col, alpha, false);
            } else if (collider->shape == Shape::Sphere) {
                drawWireSphere(dbg, wt.position, collider->radius, col, alpha, false);
            } else {
                drawWireCapsule(dbg, wt.position, collider->radius, collider->segment, col, alpha,
                                false);
            }
        }

        // 2. Point & Spot Light ranges / cones
        if (const auto *pl = e.tryGet<PointLightComponent>(); pl && (flags.showLights || sel)) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : pl->color;
            if (pl->isSpot()) {
                drawSpotCone(dbg, wt.position, pl->direction, pl->range,
                             pl->outerConeCos, col, sel ? 0.75f : 0.35f);
            } else if (sel || flags.showLights) {
                if (sel)
                    drawWireSphere(dbg, wt.position, pl->range, col, 0.42f, false);
            }
        }

        // 3. Spatial Audio min/max attenuation spheres
        if (const auto *as = e.tryGet<AudioSourceComponent>();
            as && as->spatial && (flags.showAudio || sel)) {
            Vec3 colMin{0.98, 0.68, 0.24};
            Vec3 colMax{0.96, 0.42, 0.22};
            drawWireSphere(dbg, wt.position, as->minDistance, colMin,
                           sel ? 0.65f : 0.35f, false);
            if (sel || flags.showAudio) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, as->maxDistance, 28,
                               colMax, sel ? 0.40f : 0.22f, false);
            }
        }

        // 4. Reflection Probe influence bounds
        if (const auto *rp = e.tryGet<ReflectionProbeComponent>(); rp && (flags.showProbes || sel)) {
            Vec3 col{0.34, 0.86, 0.96};
            if (flags.showProbes)
                drawWireSphere(dbg, wt.position, rp->radius, col,
                               sel ? 0.50f : 0.24f, false);
        }
    }

    // 5. Scene Camera Rig frustum pyramid
    if (flags.showCameraFrustum) {
        drawCameraFrustum(dbg, scene.rig.camera, scene.rig.projection, {0.82, 0.56, 0.98}, 0.75f);
    }

    // 6. Baked 3D Recast & Detour NavMesh overlay
    if (flags.showNavGrid && navMesh && navMesh->valid())
        navMesh->emitDebug(dbg);
}

} // namespace sos::editor
