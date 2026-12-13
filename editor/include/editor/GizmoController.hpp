#pragma once
#include "editor/EditorCamera.hpp"
#include "editor/EditorState.hpp"
#include "render/DebugDraw.hpp"
#include "scene/Scene.hpp"
#include <optional>

namespace sos::editor {

enum class GizmoHandle : std::uint8_t {
    None = 0,
    AxisX,
    AxisY,
    AxisZ,
    PlaneXY,
    PlaneXZ,
    PlaneYZ,
    UniformScale
};

struct GizmoTransformDelta {
    std::uint64_t entityId = 0;
    TransformComponent before;
    TransformComponent after;
};

/// Scale-invariant 3D Translate / Rotate / Scale gizmo hit-tester, drag solver, and DebugDraw emitter.
class GizmoController {
    GizmoHandle hovered_ = GizmoHandle::None;
    GizmoHandle active_ = GizmoHandle::None;
    std::uint64_t dragEntityId_ = 0;
    TransformComponent beforeTransform_{};
    Vec3 dragOrigin_{};
    Vec3 dragAxes_[3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 dragPlaneNormal_{0, 1, 0};
    Vec3 dragStartHit_{};
    double dragStartAxisT_ = 0.0;
    double dragStartAngle_ = 0.0;
    double dragStartMouseX_ = 0.0;
    bool dragChanged_ = false;

    static void computeBasis(const WorldTransform &wt, GizmoSpace space, Vec3 outAxes[3]);
    static double gizmoScale(Vec3 origin, Vec3 camPos);

  public:
    bool isDragging() const { return active_ != GizmoHandle::None; }
    GizmoHandle hoveredHandle() const { return hovered_; }
    GizmoHandle activeHandle() const { return active_; }

    GizmoHandle hitTest(const Scene &scene, const EditorState &state, const EditorCamera &cam,
                        double localX, double localY, const FrameSize &vpFrame);

    bool beginDrag(const Scene &scene, const EditorState &state, const EditorCamera &cam,
                   double localX, double localY, const FrameSize &vpFrame);
    void updateDrag(Scene &scene, const EditorState &state, const EditorCamera &cam,
                    double localX, double localY, const FrameSize &vpFrame);
    std::optional<GizmoTransformDelta> endDrag(const Scene &scene);
    void cancelDrag(Scene &scene);

    void emitDebug(DebugDraw &dbg, const Scene &scene, const EditorState &state,
                   const EditorCamera &cam) const;
};

} // namespace sos::editor
