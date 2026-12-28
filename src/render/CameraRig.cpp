#include "render/CameraRig.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

void CameraRig::orbit(double dYaw, double dPitch, double dZoom) {
    orbitYaw = std::remainder(orbitYaw + dYaw, 2.0 * pi);
    orbitPitch = std::clamp(orbitPitch + dPitch, orbitMinPitch, orbitMaxPitch);
    orbitDistance = std::clamp(orbitDistance + dZoom, orbitMinDistance, orbitMaxDistance);
}

void CameraRig::follow(Vec3 target, double dt) { follow(target, dt, nullptr, nullptr); }

void CameraRig::follow(Vec3 target, double dt, const Scene *scene, const Entity *ignore) {
    if (mode == CameraMode::FirstPerson) {
        camera.position = target + Vec3{0, eyeHeight, 0};
        initialized = false;
        activeDistance = -1.0;
        return;
    }

    const bool useOrbit = (mode == CameraMode::ThirdPerson && orbitEnabled);
    Vec3 lookTarget = useOrbit ? (target + orbitTargetOffset) : target;
    Vec3 goal;
    if (useOrbit) {
        const double pitchAngle = std::clamp(orbitPitch, orbitMinPitch, orbitMaxPitch);
        const double dist = std::clamp(orbitDistance, orbitMinDistance, orbitMaxDistance);
        const double cosP = std::cos(pitchAngle);
        // Camera looks along (sin(yaw)*cos(-pitch), sin(-pitch), -cos(yaw)*cos(-pitch)),
        // so camera sits behind target along the opposite direction.
        const Vec3 backDir{float(-std::sin(orbitYaw) * cosP), float(std::sin(pitchAngle)),
                           float(std::cos(orbitYaw) * cosP)};
        goal = lookTarget + backDir * float(dist);
    } else {
        auto offset = mode == CameraMode::TopDown ? overheadOffset : followOffset;
        goal = target + offset;
    }

    if (avoidCollisions && mode == CameraMode::ThirdPerson && scene) {
        Vec3 pivot = useOrbit ? lookTarget : (target + pivotOffset);
        Vec3 arm = goal - pivot;
        double desiredDist = length(arm);
        if (desiredDist > 1e-4) {
            Vec3 dir = arm * float(1.0 / desiredDist);
            double allowedDist = desiredDist;
            if (scene->physics) {
                if (auto hit = scene->physics->sphereCast(*scene, {pivot, dir}, collisionRadius,
                                                          desiredDist, collisionMask,
                                                          ignore ? ignore->id() : 0)) {
                    allowedDist = std::max(minFollowDistance, hit->distance - 0.05);
                }
            }
            if (!initialized || activeDistance < 0.0) {
                activeDistance = allowedDist;
            } else {
                double rate = allowedDist < activeDistance ? pullInSpeed : recoverSpeed;
                double blend = 1.0 - std::exp(-rate * std::max(0.0, dt));
                activeDistance += (allowedDist - activeDistance) * blend;
            }
            goal = pivot + dir * float(activeDistance);
            camera.position = goal;
            initialized = true;
            auto lookDir = unit(pivot - camera.position, {0, -1, 0});
            camera.yaw = std::atan2(lookDir.x, -lookDir.z);
            camera.pitch = std::asin(std::clamp(lookDir.y, -1.f, 1.f));
            return;
        }
    }

    activeDistance = -1.0;
    const double rate = std::max(0.01, followSmoothness);
    camera.position = initialized
                          ? camera.position +
                                (goal - camera.position) * float(1.0 - std::exp(-rate * std::max(0.0, dt)))
                          : goal;
    initialized = true;
    auto dir = unit(lookTarget - camera.position, {0, -1, 0});
    camera.yaw = std::atan2(dir.x, -dir.z);
    camera.pitch = std::asin(std::clamp(dir.y, -1.f, 1.f));
}

Ray CameraRig::screenToWorldRay(double x, double y, unsigned w, unsigned h) const {
    w = std::max(1u, w);
    h = std::max(1u, h);
    return projection.ray(camera, 2 * x / w - 1, 1 - 2 * y / h, double(w) / h);
}

Ray CameraRig::screenToWorldRay(double x, double y, const FrameSize &frame) const {
    return projection.ray(camera, frame.ndcX(x), frame.ndcY(y), frame.aspect);
}

CameraRig::ScreenPoint CameraRig::worldToScreen(Vec3 worldPos, unsigned w, unsigned h) const {
    w = std::max(1u, w);
    h = std::max(1u, h);
    auto proj = projection.project(camera, worldPos, double(w) / double(h));
    if (!proj)
        return {};
    ScreenPoint out;
    out.x = float((proj->x + 1.0) * 0.5 * double(w));
    out.y = float((1.0 - proj->y) * 0.5 * double(h));
    out.depth = float(proj->depth);
    out.inFront = true;
    out.visible = out.x >= 0.f && out.x <= float(w) && out.y >= 0.f && out.y <= float(h);
    return out;
}

CameraRig::ScreenPoint CameraRig::worldToScreen(Vec3 worldPos, const FrameSize &frame) const {
    const float w = float(std::max(1u, frame.window.x));
    const float h = float(std::max(1u, frame.window.y));
    auto proj = projection.project(camera, worldPos, frame.aspect);
    if (!proj)
        return {};
    ScreenPoint out;
    out.x = float((proj->x + 1.0) * 0.5) * w;
    out.y = float((1.0 - proj->y) * 0.5) * h;
    out.depth = float(proj->depth);
    out.inFront = true;
    out.visible = out.x >= 0.f && out.x <= w && out.y >= 0.f && out.y <= h;
    return out;
}

} // namespace sos
