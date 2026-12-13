#pragma once
#include "game/UiContext.hpp"
#include "game/UiDockLayout.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_set>

namespace sos::editor {

enum class EditorMode : std::uint8_t { Edit = 0, Playing, Paused };
enum class GizmoTool : std::uint8_t { Select = 0, Translate, Rotate, Scale };
enum class GizmoSpace : std::uint8_t { World = 0, Local };
enum class ThemePreset : std::uint8_t { DarkGlass = 0, Light, Minimal, HighContrast };

/// Editable Scene subclass used by SOS Studio.
class EditorScene : public Scene {
  public:
    void build() override;
    void buildDefault();
    void buildBlank();
};

/// Central serializable/inspectable state of the Studio workspace (pure headless SosEditorLib).
struct EditorState {
    EditorMode mode = EditorMode::Edit;
    GizmoTool tool = GizmoTool::Translate;
    GizmoSpace space = GizmoSpace::World;

    bool snapEnabled = false;
    float snapTranslate = 0.5f;
    float snapRotateDeg = 15.f;
    float snapScale = 0.25f;

    bool showGrid = true;
    bool wireframe = false;
    float renderScale = 1.f;
    Antialiasing antialiasing = Antialiasing::Fxaa;
    ThemePreset themePreset = ThemePreset::DarkGlass;

    std::uint64_t selectedId = 0;
    std::string currentScenePath;
    std::string hierarchySearch;
    std::unordered_set<std::uint64_t> expandedNodes;

    // UI dock & scroll state
    UiDockState dock{};
    float hierarchyScroll = 0.f;
    float inspectorScroll = 0.f;

    // Telemetry shown in Toolbar / Status Bar
    float fps = 60.f;
    float frameMs = 16.6f;
    unsigned drawCalls = 0;
    unsigned triangles = 0;

    // PIE viewport focus
    bool pieViewportFocused = false;

    // Context menu & modal state
    bool hierarchyCtxOpen = false;
    std::uint64_t hierarchyCtxEntity = 0;
    UiRect hierarchyCtxRect{};

    enum class PendingAction : std::uint8_t { None = 0, NewScene, OpenScene, ExitApp };
    bool unsavedModalOpen = false;
    PendingAction pendingAction = PendingAction::None;

    bool pathModalOpen = false;
    bool pathModalIsSave = false;
    std::string pathModalBuffer;

    UiToastQueue toasts;

    UiTheme resolvedTheme() const;
};

} // namespace sos::editor
