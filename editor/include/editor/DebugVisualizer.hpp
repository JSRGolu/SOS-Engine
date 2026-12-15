#pragma once
#include "ai/NavGrid.hpp"
#include "editor/EditorState.hpp"
#include "render/DebugDraw.hpp"
#include "scene/Scene.hpp"

namespace sos::editor {

/// Configurable 3D debug wireframe overlay toggles (Milestone 4.2).
struct DebugOverlayFlags {
    bool showColliders = false;
    bool showLights = true;
    bool showAudio = false;
    bool showProbes = false;
    bool showNavGrid = false;
    bool showCameraFrustum = false;
};

/// Emits 3D wireframes for Entity colliders (from Entity::shape()), Point/Spot lights & cones,
/// Audio min/max attenuation spheres, ReflectionProbes, baked NavGrid cells, and Scene Camera frustum.
class DebugVisualizer {
  public:
    static void emit(DebugDraw &dbg, const Scene &scene, const EditorState &state,
                     const DebugOverlayFlags &flags, const NavGrid *navGrid = nullptr);
};

} // namespace sos::editor
