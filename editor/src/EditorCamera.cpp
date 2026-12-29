#include "editor/EditorCamera.hpp"
#include <algorithm>
#include <cmath>

namespace sos::editor {

EditorCamera::EditorCamera() { reset(); }

void EditorCamera::reset() {
    pivot_ = {0.0, 0.6, 0.0};
    distance_ = 10.5;
    cam_.yaw = 0.42;
    cam_.pitch = -0.36;
    proj_ = Projection::perspective(Projection::focalFromFovDegrees(60.0), 0.08, 1000.0);
    syncPositionFromPivot();
}

void EditorCamera::syncPositionFromPivot() {
    cam_.position = pivot_ - cam_.forward() * float(distance_);
}

void EditorCamera::update(const EditorCameraInput &in) {
    constexpr double kPitchLimit = 1.535; // ~88 deg
    constexpr double kLookSens = 0.0055;

    if (in.rmbDown) {
        // Free-look in place + WASD/QE Fly-Cam
        cam_.yaw += double(in.mouseDeltaX) * kLookSens;
        cam_.pitch = std::clamp(cam_.pitch - double(in.mouseDeltaY) * kLookSens, -kPitchLimit,
                                kPitchLimit);
        double speed = 8.0 * (in.shiftDown ? 3.0 : (in.ctrlDown ? 0.3 : 1.0));
        Vec3 fwd = cam_.forward();
        Vec3 right = cam_.right();
        Vec3 up{0.0, 1.0, 0.0};
        Vec3 move = fwd * float(in.moveForward) + right * float(in.moveRight) +
                    up * float(in.moveUp);
        if (length(move) > 1e-6f)
            cam_.position += unit(move) * float(speed * in.dt);
        pivot_ = cam_.position + cam_.forward() * float(distance_);
    } else if (in.altDown && in.lmbDown) {
        // Orbit around pivot
        cam_.yaw += double(in.mouseDeltaX) * kLookSens;
        cam_.pitch = std::clamp(cam_.pitch - double(in.mouseDeltaY) * kLookSens, -kPitchLimit,
                                kPitchLimit);
        syncPositionFromPivot();
    } else if (in.mmbDown) {
        // Pan in camera right/up plane scaled by orbit distance
        double panScale = distance_ * 0.0018;
        Vec3 right = cam_.right();
        Vec3 up = cross(right, cam_.forward());
        pivot_ += right * float(-double(in.mouseDeltaX) * panScale) +
                  up * float(double(in.mouseDeltaY) * panScale);
        syncPositionFromPivot();
    }

    if (std::abs(in.scrollY) > 1e-5f) {
        distance_ = std::clamp(distance_ * std::pow(0.88, double(in.scrollY)), 0.4, 300.0);
        syncPositionFromPivot();
    }
}

void EditorCamera::focusPoint(Vec3 center, double boundRadius) {
    pivot_ = center;
    distance_ = std::clamp(std::max(2.5, boundRadius * 2.8), 1.0, 120.0);
    syncPositionFromPivot();
}

void EditorCamera::focusEntity(const Scene &scene, std::uint64_t entityId) {
    Entity e = scene.find(entityId);
    if (!e)
        return;
    WorldTransform wt = scene.worldTransform(e, false);
    double r = std::max(0.75, double(wt.maxAxisScale()));
    const auto *mp = e.tryGet<MeshComponent>();
    if (mp && mp->asset && !mp->asset->empty()) {
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (const auto &v : *mp->asset) {
            lo.x = std::min(lo.x, v.x);
            lo.y = std::min(lo.y, v.y);
            lo.z = std::min(lo.z, v.z);
            hi.x = std::max(hi.x, v.x);
            hi.y = std::max(hi.y, v.y);
            hi.z = std::max(hi.z, v.z);
        }
        Vec3 centerL = (lo + hi) * 0.5f;
        Vec3 halfL = (hi - lo) * 0.5f;
        double localR = std::max(0.25, double(length(halfL)));
        focusPoint(wt.transformPoint(centerL), localR * double(wt.maxAxisScale()));
        return;
    }
    focusPoint(wt.position, r);
}

Ray EditorCamera::screenToWorldRay(double localX, double localY, const FrameSize &vpFrame) const {
    double w = std::max(1.0, double(vpFrame.window.x));
    double h = std::max(1.0, double(vpFrame.window.y));
    double ndcX = (localX / w) * 2.0 - 1.0;
    double ndcY = 1.0 - (localY / h) * 2.0;
    return proj_.ray(cam_, ndcX, ndcY, vpFrame.aspect);
}

CameraRig::ScreenPoint EditorCamera::worldToScreen(Vec3 worldPos, const FrameSize &vpFrame) const {
    CameraRig::ScreenPoint sp{};
    auto p = proj_.project(cam_, worldPos, vpFrame.aspect);
    if (!p)
        return sp;
    sp.inFront = true;
    sp.depth = float(p->depth);
    sp.x = float((p->x * 0.5 + 0.5) * double(vpFrame.window.x));
    sp.y = float((0.5 - p->y * 0.5) * double(vpFrame.window.y));
    sp.visible = (sp.x >= 0.f && sp.x <= float(vpFrame.window.x) && sp.y >= 0.f &&
                  sp.y <= float(vpFrame.window.y));
    return sp;
}

} // namespace sos::editor
