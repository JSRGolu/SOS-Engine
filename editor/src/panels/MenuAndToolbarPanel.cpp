#include "PanelCommon.hpp"
#include <algorithm>
#include <array>
#include <cstdio>

namespace sos::editor {

void EditorPanels::drawMenuBar(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                               EditorPanelActions &act, const ProjectWorkspace *ws,
                               AssetCache *assets) {
    const bool inEdit = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    if (!ui.beginMenuBar(state.dock.menuBarHeight))
        return;

    if (ui.beginMenu("m_file", "File")) {
        if (ui.menuItem("New Project...", {}, inEdit))
            act.requestNewProject = true;
        if (ui.menuItem("Open Project...", {}, inEdit))
            act.requestOpenProject = true;
        if (ui.menuItem("Import Asset...", {}, inEdit && ws && ws->isOpen()))
            act.requestImportAsset = true;
        if (ui.menuItem("New Scene", "Ctrl+N", inEdit))
            act.requestNew = true;
        if (ui.menuItem("Open Scene...", "Ctrl+O", inEdit))
            act.requestOpen = true;
        if (ui.menuItem("Save", "Ctrl+S", inEdit))
            act.requestSave = true;
        if (ui.menuItem("Save As...", "Ctrl+Sh+S", inEdit))
            act.requestSaveAs = true;
        if (ui.menuItem("Export Game...", {}, inEdit))
            act.requestExportGame = true;
        if (ui.menuItem("Exit", "Alt+F4"))
            act.requestExit = true;
        ui.endMenu();
    }

    if (ui.beginMenu("m_edit", "Edit")) {
        std::string uLbl = undo.canUndo() ? ("Undo " + undo.undoLabel()) : "Undo";
        std::string rLbl = undo.canRedo() ? ("Redo " + undo.redoLabel()) : "Redo";
        if (ui.menuItem(uLbl, "Ctrl+Z", inEdit && undo.canUndo())) {
            undo.undo(scene);
            if (state.selectedId && !scene.find(state.selectedId))
                state.selectedId = 0;
        }
        if (ui.menuItem(rLbl, "Ctrl+Y", inEdit && undo.canRedo())) {
            undo.redo(scene);
        }
        if (ui.menuItem("Duplicate", "Ctrl+D", state.selectedId != 0))
            duplicateEntity(scene, undo, state, state.selectedId, opt);
        if (ui.menuItem("Delete", "Del", state.selectedId != 0))
            deleteEntity(scene, undo, state, state.selectedId, opt);
        if (ui.menuItem("Save as Prefab", {}, state.selectedId != 0 && ws && ws->isOpen()))
            act.requestSavePrefabEntity = state.selectedId;
        if (ui.menuItem("Frame Selected", "F", state.selectedId != 0))
            act.requestFocusSelected = true;
        ui.endMenu();
    }

    if (ui.beginMenu("m_create", "Create")) {
        if (ui.menuItem("Empty Entity"))
            createEntity(scene, undo, state, CreateEntityKind::Empty, 0, opt);
        if (ui.menuItem("Cube"))
            createEntity(scene, undo, state, CreateEntityKind::Cube, 0, opt);
        if (ui.menuItem("Sphere"))
            createEntity(scene, undo, state, CreateEntityKind::Sphere, 0, opt);
        if (ui.menuItem("Plane"))
            createEntity(scene, undo, state, CreateEntityKind::Plane, 0, opt);
        if (ui.menuItem("Cylinder"))
            createEntity(scene, undo, state, CreateEntityKind::Cylinder, 0, opt);
        if (ui.menuItem("glTF Model"))
            createEntity(scene, undo, state, CreateEntityKind::GltfModel, 0, opt);
        if (ui.menuItem("Point Light"))
            createEntity(scene, undo, state, CreateEntityKind::PointLight, 0, opt);
        if (ui.menuItem("Spot Light"))
            createEntity(scene, undo, state, CreateEntityKind::SpotLight, 0, opt);
        if (ui.menuItem("Particle Emitter"))
            createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter, 0, opt);
        if (ui.menuItem("Ribbon Trail"))
            createEntity(scene, undo, state, CreateEntityKind::Trail, 0, opt);
        if (ui.menuItem("Blank Terrain"))
            createEntity(scene, undo, state, CreateEntityKind::Terrain, 0, opt);
        if (ui.menuItem("Audio Source"))
            createEntity(scene, undo, state, CreateEntityKind::AudioSource, 0, opt);
        if (ui.menuItem("Camera"))
            createEntity(scene, undo, state, CreateEntityKind::Camera, 0, opt);
        if (ui.menuItem("Skybox (HDRI)"))
            createEntity(scene, undo, state, CreateEntityKind::Skybox, 0, opt);
        if (ui.menuItem("Character Controller"))
            createEntity(scene, undo, state, CreateEntityKind::CharacterController, 0, opt);
        if (ui.menuItem("NavAgent"))
            createEntity(scene, undo, state, CreateEntityKind::NavAgent, 0, opt);
        ui.endMenu();
    }

    if (ui.beginMenu("m_view", "View")) {
        if (ui.menuItem("Show Grid", {}, true, state.showGrid))
            state.showGrid = !state.showGrid;
        const bool isWire = (state.shadingMode == ViewportShadingMode::Wireframe);
        if (ui.menuItem("Wireframe", {}, true, isWire)) {
            state.wireframe = !isWire;
            state.shadingMode =
                state.wireframe ? ViewportShadingMode::Wireframe : ViewportShadingMode::Rendered;
        }
        if (ui.menuItem("Hierarchy Panel", {}, true, state.dock.showLeft))
            state.dock.showLeft = !state.dock.showLeft;
        if (ui.menuItem("Inspector Panel", {}, true, state.dock.showRight))
            state.dock.showRight = !state.dock.showRight;
        if (ui.menuItem("Bottom Dock (Assets/Effects)", {}, true, state.dock.showBottom))
            state.dock.showBottom = !state.dock.showBottom;
        if (ui.menuItem("Effects & Atmosphere", {}, true,
                        state.dock.showBottom && state.bottomTab == 1)) {
            state.dock.showBottom = true;
            state.bottomTab = 1;
        }
        if (ui.menuItem("Terrain World Editor", {}, true,
                        state.dock.showBottom && state.bottomTab == 2)) {
            state.dock.showBottom = true;
            state.bottomTab = 2;
        }
        if (ui.menuItem("Visual UI Designer", {}, true,
                        state.dock.showBottom && state.bottomTab == 3)) {
            state.dock.showBottom = true;
            state.bottomTab = 3;
        }
        if (ui.menuItem("Debug: Colliders", {}, true, state.showColliders))
            state.showColliders = !state.showColliders;
        if (ui.menuItem("Debug: Audio Spheres", {}, true, state.showAudioOverlay))
            state.showAudioOverlay = !state.showAudioOverlay;
        if (ui.menuItem("Debug: Camera Frustum", {}, true, state.showCameraFrustum))
            state.showCameraFrustum = !state.showCameraFrustum;
        if (ui.menuItem("Debug: NavMesh", {}, true, state.showNavGridOverlay))
            state.showNavGridOverlay = !state.showNavGridOverlay;
        if (ui.menuItem("Bake NavMesh"))
            act.requestBakeNavGrid = true;
        if (ui.menuItem("Reset Editor Camera"))
            act.requestResetCamera = true;
        if (ui.menuItem("Theme: Dark Glass", {}, true, state.themePreset == ThemePreset::DarkGlass))
            state.themePreset = ThemePreset::DarkGlass;
        if (ui.menuItem("Theme: Light", {}, true, state.themePreset == ThemePreset::Light))
            state.themePreset = ThemePreset::Light;
        if (ui.menuItem("Theme: Minimal", {}, true, state.themePreset == ThemePreset::Minimal))
            state.themePreset = ThemePreset::Minimal;
        if (ui.menuItem("Theme: High Contrast", {}, true,
                        state.themePreset == ThemePreset::HighContrast))
            state.themePreset = ThemePreset::HighContrast;
        ui.endMenu();
    }

    if (ui.beginMenu("m_play", "Play")) {
        if (ui.menuItem(inEdit ? "Play in Editor" : "Stop Playing", "F5"))
            act.requestPlayToggle = true;
        if (ui.menuItem(state.mode == EditorMode::Paused ? "Resume" : "Pause", "F6", !inEdit))
            act.requestPauseToggle = true;
        if (ui.menuItem("Step Frame", {}, state.mode == EditorMode::Paused))
            act.requestStepFrame = true;
        ui.endMenu();
    }

    ui.endMenuBar();
}

void EditorPanels::drawToolbar(UiContext &ui, EditorState &state, UndoStack &undo,
                               EditorPanelActions &act) {
    UiRect bar{0.f, state.dock.menuBarHeight, ui.input().windowWidth, state.dock.toolbarHeight};
    ui.registerHitRect(bar);
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bar.x, bar.y, bar.w, bar.h, th.panelBg, 0.96f);
    c.rect(bar.x, bar.y + bar.h - 1.f, bar.w, 1.f, th.border, std::max(0.20f, th.borderAlpha));

    const float y = bar.y + 6.f;
    const float h = bar.h - 12.f;
    float x = 10.f;

    auto toolBtn = [&](std::string_view id, std::string_view lbl, GizmoTool t, float w) {
        if (ui.buttonAt(id, {x, y, w, h}, lbl, state.tool == t))
            state.tool = t;
        x += w + 4.f;
    };
    toolBtn("tb_sel", "Sel [Q]", GizmoTool::Select, 64.f);
    toolBtn("tb_mov", "Move [W]", GizmoTool::Translate, 72.f);
    toolBtn("tb_rot", "Rot [E]", GizmoTool::Rotate, 64.f);
    toolBtn("tb_scl", "Scl [R]", GizmoTool::Scale, 64.f);

    x += 8.f;
    if (ui.buttonAt("tb_space", {x, y, 76.f, h},
                    state.space == GizmoSpace::World ? "World [X]" : "Local [X]",
                    state.space == GizmoSpace::Local)) {
        state.space = (state.space == GizmoSpace::World) ? GizmoSpace::Local : GizmoSpace::World;
    }
    x += 80.f;

    if (ui.buttonAt("tb_snap", {x, y, 70.f, h}, "Snap [G]", state.snapEnabled))
        state.snapEnabled = !state.snapEnabled;
    x += 74.f;

    if (ui.buttonAt("tb_grid", {x, y, 52.f, h}, "Grid", state.showGrid))
        state.showGrid = !state.showGrid;
    x += 56.f;
    if (ui.buttonAt("tb_col", {x, y, 64.f, h}, "ColDbg", state.showColliders))
        state.showColliders = !state.showColliders;
    x += 68.f;
    if (ui.buttonAt("tb_c3d", {x, y, 36.f, h}, "3D", state.centerMode == 0))
        state.centerMode = 0;
    x += 40.f;
    if (ui.buttonAt("tb_cui", {x, y, 36.f, h}, "UI", state.centerMode == 1)) {
        state.centerMode = 1;
        state.dock.showBottom = true;
        state.bottomTab = 3;
    }

    const bool playing = state.mode != EditorMode::Edit;
    const bool paused = state.mode == EditorMode::Paused;
    const float pieW = playing ? 210.f : 96.f;
    float px = std::max(x + 66.f, (bar.w - pieW) * 0.5f);
    if (!playing) {
        if (ui.buttonAt("tb_play", {px, y, 96.f, h}, "> Play [F5]", true))
            act.requestPlayToggle = true;
    } else {
        if (ui.buttonAt("tb_pause", {px, y, 74.f, h}, paused ? "Resume" : "Pause", paused))
            act.requestPauseToggle = true;
        px += 78.f;
        if (ui.buttonAt("tb_step", {px, y, 54.f, h}, "Step", false) && paused)
            act.requestStepFrame = true;
        px += 58.f;
        if (ui.buttonAt("tb_stop", {px, y, 74.f, h}, "[] Stop", true))
            act.requestPlayToggle = true;
    }

    char telem[96]{};
    std::snprintf(telem, sizeof(telem), "%s  %.0f FPS  %u draws  %u tris",
                  undo.isDirty() ? "*UNSAVED" : "SAVED", double(state.fps), state.drawCalls,
                  state.triangles);
    c.textAligned(bar.w - 300.f, bar.y, 288.f, bar.h, telem, 1.15f,
                  undo.isDirty() ? th.accent : th.muted, TextAlign::End, TextAlign::Center, 0.95f,
                  th.font);
}

void EditorPanels::drawStatusBar(UiContext &ui, const Scene &scene, const EditorState &state,
                                 const UndoStack &undo, const ProjectWorkspace *ws, UiRect bounds) {
    ui.registerHitRect(bounds);
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bounds.x, bounds.y, bounds.w, bounds.h, th.headerBg, 0.98f);
    c.rect(bounds.x, bounds.y, bounds.w, 1.f, th.border, std::max(0.20f, th.borderAlpha));

    std::string projLabel = (ws && ws->isOpen()) ? ("[" + ws->manifest().name + "]  ") : "";
    std::string sceneLabel =
        state.currentScenePath.empty() ? "Untitled Scene" : state.currentScenePath;
    if (undo.isDirty())
        sceneLabel += " *";

    std::size_t activeCount = 0;
    for (const auto &ep : scene.entities())
        if (ep.active())
            ++activeCount;

    std::string selStr = "None";
    if (Entity e = scene.find(state.selectedId))
        selStr = e.name() + " (#" + std::to_string(e.id()) + ")";

    std::string leftTxt = projLabel + sceneLabel + "   |   Entities: " +
                          std::to_string(activeCount) + "   |   Selected: " + selStr;
    const float ts = panel_detail::uiTextScale(th, 1.1f);
    c.textAligned(bounds.x + 10.f, bounds.y, bounds.w * 0.70f, bounds.h, leftTxt, ts, th.muted,
                  TextAlign::Start, TextAlign::Center, 0.95f, th.font);

    char rightTxt[96]{};
    std::snprintf(rightTxt, sizeof(rightTxt), "SOS Studio v2.0  |  %s  |  %.1f ms",
                  state.backendName.c_str(), double(state.frameMs));
    c.textAligned(bounds.x + bounds.w * 0.70f, bounds.y, bounds.w * 0.30f - 10.f, bounds.h,
                  rightTxt, ts, th.accent, TextAlign::End, TextAlign::Center, 0.95f, th.font);
}

void EditorPanels::drawModals(UiContext &ui, EditorState &state, EditorPanelActions &act) {
    if (state.unsavedModalOpen) {
        if (ui.beginModal("m_unsaved", 380.f, 168.f, "Unsaved Changes", &state.unsavedModalOpen)) {
            ui.wrappedText("Your scene has unsaved edits. Save before continuing?", 1.25f);
            ui.spacing(12.f);
            ui.beginRow(3, 30.f);
            if (ui.button("Save", 0.f, true)) {
                state.unsavedModalOpen = false;
                act.unsavedSaveAndContinue = true;
            }
            if (ui.button("Discard")) {
                state.unsavedModalOpen = false;
                act.unsavedDiscardAndContinue = true;
            }
            if (ui.button("Cancel")) {
                state.unsavedModalOpen = false;
                state.pendingAction = EditorState::PendingAction::None;
            }
            ui.endRow();
            ui.endModal();
        }
    }

    if (state.pathModalOpen) {
        std::string title = state.pathModalIsSave ? "Save Scene As" : "Open Scene";
        if (ui.beginModal("m_path", 440.f, 162.f, title, &state.pathModalOpen)) {
            ui.textInput("pm_in", "Path", state.pathModalBuffer, 240, "Scenes/Main.sos.json");
            ui.spacing(10.f);
            ui.beginRow(2, 30.f);
            if (ui.button(state.pathModalIsSave ? "Save" : "Open", 0.f, true)) {
                act.pathModalConfirmed = true;
                act.pathModalValue = state.pathModalBuffer;
                act.pathModalIsSave = state.pathModalIsSave;
                state.pathModalOpen = false;
            }
            if (ui.button("Cancel"))
                state.pathModalOpen = false;
            ui.endRow();
            ui.endModal();
        }
    }

    if (state.newProjectModalOpen) {
        if (ui.beginModal("m_newproj", 460.f, 200.f, "New SOS Project",
                          &state.newProjectModalOpen)) {
            ui.textInput("np_name", "Project Name", state.newProjectNameBuffer, 64, "MySosGame");
            ui.textInput("np_dir", "Folder Path", state.newProjectDirBuffer, 240,
                         "D:/Projects/MySosGame");
            ui.spacing(10.f);
            ui.beginRow(2, 30.f);
            if (ui.button("Create Project", 0.f, true)) {
                act.newProjectConfirmed = true;
                act.newProjectDir = state.newProjectDirBuffer;
                act.newProjectName = state.newProjectNameBuffer;
                state.newProjectModalOpen = false;
            }
            if (ui.button("Cancel"))
                state.newProjectModalOpen = false;
            ui.endRow();
            ui.endModal();
        }
    }

    if (state.exportModalOpen) {
        if (ui.beginModal("m_export", 500.f, 360.f, "Export Standalone Game",
                          &state.exportModalOpen)) {
            static constexpr std::array<std::string_view, 2> kExpModes{
                "Standalone App (SosRuntime)", "C++20 CMake Project"};
            ui.dropdown("exp_mode", "Export Mode", state.exportModeIdx, kExpModes);
            ui.textInput("exp_title", "Game Title", state.exportTitleBuffer, 64, "My SOS Game");
            ui.textInput("exp_out", "Output Folder", state.exportOutputDirBuffer, 240, "dist");
            ui.textInput("exp_sc", "Startup Scene", state.exportStartupSceneBuffer, 160,
                         "Scenes/Main.sos.json");
            ui.textInput("exp_ui", "Optional HUD (.ui.json)", state.exportUiHudBuffer, 160, "");
            static constexpr std::array<std::string_view, 3> kResList{
                "1280 x 720 (HD)", "1920 x 1080 (Full HD)", "1600 x 900"};
            ui.dropdown("exp_res", "Window Size", state.exportResIdx, kResList);
            ui.checkbox("Launch Fullscreen", state.exportFullscreen);
            ui.spacing(8.f);
            ui.beginRow(2, 30.f);
            if (ui.button("Export Game", 0.f, true)) {
                act.exportGameConfirmed = true;
                state.exportModalOpen = false;
            }
            if (ui.button("Cancel"))
                state.exportModalOpen = false;
            ui.endRow();
            ui.endModal();
        }
    }
}

} // namespace sos::editor
