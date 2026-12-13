#pragma once
#include "core/Math.hpp"
#include "render/Camera.hpp"
#include "render/FrameSize.hpp"
#include "render/Projection.hpp"
#include "scene/Scene.hpp"

namespace sos::editor {

struct EditorCameraInput {
    float mouseDeltaX = 0.f;
    float mouseDeltaY = 0.f;
    float scrollY = 0.f;
    bool rmbDown = false;
    bool mmbDown = false;
    bool lmbDown = false;
    bool altDown = false;
    bool shiftDown = false;
    bool ctrlDown = false;
    // Fly-Cam keys (active while rmbDown)
    float moveForward = 0.f; // W - S
    float moveRight = 0.f;   // D - A
    float moveUp = 0.f;      // E - Q
    double dt = 1.0 / 60.0;
};

/// Edit-mode 3D perspective camera supporting Orbit (Alt+LMB), Pan (MMB), Dolly (Wheel),
/// RMB+WASD/QE Fly-Cam, and `F` Focus framing.
class EditorCamera {
    Camera cam_{};
    Projection proj_{};
    Vec3 pivot_{0.0, 0.5, 0.0};
    double distance_ = 10.5;

    void syncPositionFromPivot();

  public:
    EditorCamera();
    void reset();
    void update(const EditorCameraInput &in);
    void focusPoint(Vec3 center, double boundRadius = 1.0);
    void focusEntity(const Scene &scene, std::uint64_t entityId);

    const Camera &camera() const { return cam_; }
    const Projection &projection() const { return proj_; }
    Vec3 pivot() const { return pivot_; }
    double distance() const { return distance_; }

    Ray screenToWorldRay(double localX, double localY, const FrameSize &vpFrame) const;
    CameraRig::ScreenPoint worldToScreen(Vec3 worldPos, const FrameSize &vpFrame) const;
};

} // namespace sos::editor
