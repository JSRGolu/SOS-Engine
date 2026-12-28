#pragma once
#include "assets/AssetCache.hpp"
#include "editor/AssetDatabase.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorState.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "editor/TerrainBrushTool.hpp"
#include "editor/UndoStack.hpp"
#include "game/UiContext.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <optional>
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
    ParticleEmitter,
    Trail,
    Terrain,
    AudioSource,
    GltfModel,
    CharacterController,
    NavAgent,
    Camera,
    Skybox
};

struct EditorPanelActions {
    UiDockRects dock{};
    bool requestNew = false;
    bool requestOpen = false;
    bool requestSave = false;
    bool requestSaveAs = false;
    bool requestExit = false;

    // Milestone 2: Project & Asset actions
    bool requestNewProject = false;
    bool requestOpenProject = false;
    bool requestImportAsset = false;
    bool requestRefreshAssets = false;
    std::string requestOpenScenePath;
    std::string requestPreviewAudioPath;
    bool requestStopAudioPreview = false;
    std::string requestSpawnModelPath;
    std::string requestInstantiatePrefabPath;
    std::string requestApplyMaterialPath;
    std::uint64_t requestSavePrefabEntity = 0;
    std::uint64_t requestSaveMaterialEntity = 0;

    // Viewport drop payload (model / prefab / material / audio dragged onto 3D viewport)
    std::optional<UiDragPayload> viewportDrop;
    float viewportDropX = 0.f;
    float viewportDropY = 0.f;

    bool newProjectConfirmed = false;
    std::string newProjectDir;
    std::string newProjectName;

    // Milestone 5: Export Game actions
    bool requestExportGame = false;
    bool exportGameConfirmed = false;

    bool requestPlayToggle = false;
    bool requestPauseToggle = false;
    bool requestStepFrame = false;

    bool requestFocusSelected = false;
    bool requestResetCamera = false;
    bool requestBakeNavGrid = false;
    std::string requestOpenUiDocPath;

    bool pathModalConfirmed = false;
    std::string pathModalValue;
    bool pathModalIsSave = false;

    bool unsavedSaveAndContinue = false;
    bool unsavedDiscardAndContinue = false;
};

/// 100% Native SOS UI v2 Studio panels (pure headless SosEditorLib).
class EditorPanels {
    bool editingEntity_ = false;
    std::uint64_t editEntityId_ = 0;
    std::string editBeforeEntityJson_;

    bool editingScene_ = false;
    SceneLighting editBeforeLight_{};
    CameraRig editBeforeRig_{};
    std::uint64_t editBeforeCamTarget_ = 0;

    bool editingAudio_ = false;
    AudioSettingsSnapshot editBeforeAudio_{};

    bool openTransform_ = true;
    bool openMesh_ = true;
    bool openMaterial_ = true;
    bool openTexSlots_ = true;
    bool openLight_ = true;
    bool openCollider_ = true;
    bool openBody_ = true;
    bool openProbe_ = true;
    bool openParticles_ = true;
    bool openTrail_ = true;
    bool openTerrain_ = true;
    bool openAudio_ = true;
    bool openScript_ = true;
    bool openCameraRig_ = true;
    bool openLighting_ = true;
    bool openGltf_ = true;
    bool openCharCtrl_ = true;
    bool openNavAgent_ = true;
    bool openCamera_ = true;
    bool openSkybox_ = true;
    bool openScriptProps_ = true;
    bool openNavMesh_ = true;
    std::string newScriptPropKey_;
    std::string newScriptPropVal_;

    void drawMenuBar(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                     EditorPanelActions &act, const ProjectWorkspace *ws, AssetCache *assets);
    void drawToolbar(UiContext &ui, EditorState &state, UndoStack &undo, EditorPanelActions &act);
    void drawHierarchy(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                       UiRect bounds, EditorPanelActions &act, const ProjectWorkspace *ws,
                       AssetCache *assets);
    void drawHierarchyNode(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                           std::uint64_t entityId, int depth, EditorPanelActions &act,
                           const ProjectWorkspace *ws, AssetCache *assets);
    void drawViewportChrome(UiContext &ui, EditorState &state, UiRect vpRect,
                            EditorPanelActions &act);
    void drawInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                       const EditorCamera &edCam, UiRect bounds, EditorPanelActions &act,
                       const ProjectWorkspace *ws, AssetCache *assets);
    void drawEntityInspector(UiContext &ui, Scene &scene, Entity e, EditorState &state,
                             UndoStack &undo, EditorPanelActions &act, const ProjectWorkspace *ws,
                             AssetCache *assets);
    void drawEntityPhysicsAndAiInspector(UiContext &ui, Scene &scene, Entity e, EditorState &state,
                                         UndoStack &undo, const ProjectWorkspace *ws,
                                         AssetCache *assets);
    void drawEntityMediaAndScriptInspector(UiContext &ui, Scene &scene, Entity e,
                                           EditorState &state, UndoStack &undo,
                                           EditorPanelActions &act, const ProjectWorkspace *ws,
                                           AssetCache *assets);
    void drawSceneInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                            const EditorCamera &edCam);
    void drawBottomDock(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                        UiRect bounds, EditorPanelActions &act, ProjectWorkspace *ws,
                        AssetDatabase *assetDb, AssetCache *assets,
                        TerrainBrushSettings *terrainBrush);
    void drawAssetsTab(UiContext &ui, Scene &scene, EditorState &state, UiRect bounds,
                       EditorPanelActions &act, ProjectWorkspace *ws, AssetDatabase *assetDb);
    void drawEffectsTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                        UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets);
    void drawEffectsAtmosphere(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo);
    void drawEffectsPostFx(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo);
    void drawEffectsParticlesTrails(UiContext &ui, Scene &scene, EditorState &state,
                                    UndoStack &undo, const ProjectWorkspace *ws,
                                    AssetCache *assets);
    void drawEffectsAudioDeck(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo);
    void drawTerrainTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                        UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets,
                        TerrainBrushSettings *terrainBrush);
    void drawUiDesignerTab(UiContext &ui, EditorState &state, UiRect bounds, ProjectWorkspace *ws,
                           AssetDatabase *assetDb);
    void drawConsoleTab(UiContext &ui, EditorState &state, UiRect bounds);
    void drawStatusBar(UiContext &ui, const Scene &scene, const EditorState &state,
                       const UndoStack &undo, const ProjectWorkspace *ws, UiRect bounds);
    void drawModals(UiContext &ui, EditorState &state, EditorPanelActions &act);

  public:
    static std::uint64_t createEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                      CreateEntityKind kind, std::uint64_t parentId = 0,
                                      const SceneSerializeOptions &opt = {});
    static std::uint64_t duplicateEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                         std::uint64_t entityId,
                                         const SceneSerializeOptions &opt = {});
    static bool deleteEntity(Scene &scene, UndoStack &undo, EditorState &state,
                             std::uint64_t entityId, const SceneSerializeOptions &opt = {});
    static bool reparentEntity(Scene &scene, UndoStack &undo, EditorState &state,
                               std::uint64_t entityId, std::uint64_t newParentId);

    EditorPanelActions draw(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                            const EditorCamera &edCam, ProjectWorkspace *ws = nullptr,
                            AssetDatabase *assetDb = nullptr, AssetCache *assets = nullptr,
                            TerrainBrushSettings *terrainBrush = nullptr);
};

} // namespace sos::editor
