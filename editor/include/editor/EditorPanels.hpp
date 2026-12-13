#pragma once
#include "editor/EditorCamera.hpp"
#include "editor/EditorState.hpp"
#include "editor/UndoStack.hpp"
#include "game/UiContext.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <string>

namespace sos::editor {

enum class CreateEntityKind : std::uint8_t {
    Empty = 0,
    Cube,
    Sphere,
    Plane,
    Cylinder,
    PointLight,
    SpotLight,
    ReflectionProbe,
    ParticleEmitter
};

struct EditorPanelActions {
    UiDockRects dock{};
    bool requestNew = false;
    bool requestOpen = false;
    bool requestSave = false;
    bool requestSaveAs = false;
    bool requestExit = false;

    bool requestPlayToggle = false;
    bool requestPauseToggle = false;
    bool requestStepFrame = false;

    bool requestFocusSelected = false;
    bool requestResetCamera = false;

    bool pathModalConfirmed = false;
    std::string pathModalValue;
    bool pathModalIsSave = false;

    bool unsavedSaveAndContinue = false;
    bool unsavedDiscardAndContinue = false;
};

/// 100% Native SOS UI v2 Studio panels (pure headless SosEditorLib).
class EditorPanels {
    // Coalesced undo scratch snapshots captured when a continuous Inspector edit starts
    bool editingEntity_ = false;
    std::uint64_t editEntityId_ = 0;
    std::string editBeforeEntityJson_;

    bool editingScene_ = false;
    SceneLighting editBeforeLight_{};
    CameraRig editBeforeRig_{};
    std::uint64_t editBeforeCamTarget_ = 0;

    // Collapsing section open states
    bool openTransform_ = true;
    bool openMesh_ = true;
    bool openMaterial_ = true;
    bool openLight_ = true;
    bool openCollider_ = true;
    bool openBody_ = true;
    bool openProbe_ = true;
    bool openParticles_ = true;
    bool openCameraRig_ = true;
    bool openLighting_ = true;

    void drawMenuBar(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                     EditorPanelActions &act);
    void drawToolbar(UiContext &ui, EditorState &state, UndoStack &undo, EditorPanelActions &act);
    void drawHierarchy(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                       UiRect bounds, EditorPanelActions &act);
    void drawHierarchyNode(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                           std::uint64_t entityId, int depth, EditorPanelActions &act);
    void drawViewportChrome(UiContext &ui, const EditorState &state, UiRect vpRect);
    void drawInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                       const EditorCamera &edCam, UiRect bounds);
    void drawEntityInspector(UiContext &ui, Scene &scene, Entity &e, EditorState &state,
                             UndoStack &undo);
    void drawSceneInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                            const EditorCamera &edCam);
    void drawStatusBar(UiContext &ui, const Scene &scene, const EditorState &state,
                       const UndoStack &undo, UiRect bounds);
    void drawModals(UiContext &ui, EditorState &state, EditorPanelActions &act);

  public:
    /// Helper actions reusable by keyboard shortcuts & tests.
    static std::uint64_t createEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                      CreateEntityKind kind, std::uint64_t parentId = 0);
    static std::uint64_t duplicateEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                         std::uint64_t entityId);
    static bool deleteEntity(Scene &scene, UndoStack &undo, EditorState &state,
                             std::uint64_t entityId);
    static bool reparentEntity(Scene &scene, UndoStack &undo, EditorState &state,
                               std::uint64_t entityId, std::uint64_t newParentId);

    EditorPanelActions draw(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                            const EditorCamera &edCam);
};

} // namespace sos::editor
