#include "PanelCommon.hpp"
#include "scene/TimeOfDay.hpp"
#include <algorithm>
#include <array>

namespace sos::editor {

void EditorPanels::drawSceneInspector(UiContext &ui, Scene &scene, EditorState &state,
                                      UndoStack &undo, const EditorCamera &edCam) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginSceneEdit = [&]() {
        if (recordUndo && !editingScene_) {
            editingScene_ = true;
            editBeforeLight_ = scene.lighting;
            editBeforeRig_ = scene.rig;
            editBeforeCamTarget_ = scene.cameraTarget;
        }
    };
    auto finishSceneEdit = [&](std::string lbl) {
        if (recordUndo && editingScene_) {
            undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                std::move(lbl), editBeforeLight_, editBeforeRig_, editBeforeCamTarget_,
                scene.lighting, scene.rig, scene.cameraTarget));
            editingScene_ = false;
        }
    };

    if (ui.collapsingHeader("ch_rig", "Scene Camera Rig", openCameraRig_)) {
        static constexpr std::array<std::string_view, 3> kModes{"FirstPerson", "ThirdPerson",
                                                                "TopDown"};
        int mIdx = int(scene.rig.mode);
        if (ui.dropdown("rig_mode", "Mode", mIdx, kModes)) {
            beginSceneEdit();
            scene.rig.mode = CameraMode(mIdx);
            finishSceneEdit("Change Camera Mode");
        }

        std::vector<std::uint64_t> targetIds{0};
        std::vector<std::string> targetLabels{"None"};
        int curTargetIdx = 0;
        for (const auto &ep : scene.entities()) {
            if (!ep.active())
                continue;
            if (ep.id() == scene.cameraTarget)
                curTargetIdx = int(targetIds.size());
            targetIds.push_back(ep.id());
            targetLabels.push_back(ep.name() + " (#" + std::to_string(ep.id()) + ")");
        }
        std::vector<std::string_view> targetViews;
        targetViews.reserve(targetLabels.size());
        for (const auto &s : targetLabels)
            targetViews.push_back(s);
        if (ui.dropdown("rig_target", "Follow Target", curTargetIdx, targetViews)) {
            beginSceneEdit();
            scene.cameraTarget = targetIds[std::size_t(curTargetIdx)];
            scene.rig.resetFollowState();
            finishSceneEdit("Change Camera Target");
        }

        float fov = float(scene.rig.projection.verticalFovDegrees());
        float nearP = float(scene.rig.projection.nearPlane);
        float farP = float(scene.rig.projection.farPlane);
        if (ui.slider("Vertical FOV", fov, 25.f, 110.f, "%.1f")) {
            scene.rig.projection = Projection::perspective(
                Projection::focalFromFovDegrees(double(fov)), double(nearP), double(farP));
        }
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Camera FOV");

        if (ui.dragFloat("rig_near", "Near Plane", nearP, 0.01f, 0.01f, 10.f, "%.2f")) {
            scene.rig.projection = Projection::perspective(
                scene.rig.projection.focal, double(nearP),
                std::max(double(nearP) + 1.0, double(farP)));
        }
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Near Plane");

        if (ui.dragFloat("rig_far", "Far Plane", farP, 5.f, nearP + 5.f, 50000.f, "%.0f")) {
            scene.rig.projection = Projection::perspective(
                scene.rig.projection.focal, double(nearP), double(farP));
        }
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Far Plane");

        if (ui.button("Align Scene Camera to Viewport")) {
            beginSceneEdit();
            scene.rig.camera = edCam.camera();
            scene.rig.resetFollowState();
            finishSceneEdit("Align Scene Camera");
            state.toasts.push("Scene camera aligned to viewport");
        }
    }

    if (ui.collapsingHeader("ch_lit", "Scene Lighting & IBL", openLighting_)) {
        auto &l = scene.lighting;
        ui.vec3Field("lit_sdir", "Sun Direction", l.sunDirection, 0.03f, 0.5f);
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) {
            l.sunDirection = unit(l.sunDirection, {0, 1, 0});
            finishSceneEdit("Edit Sun Direction");
        }

        ui.colorPicker("lit_scol", "Sun Color", l.sunColor);
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Sun Color");

        ui.slider("Sun Intensity", l.sunIntensity, 0.f, 3.f, "%.2f");
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Sun Intensity");

        ui.colorPicker("lit_amb", "Ambient", l.ambient);
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Ambient");

        {
            bool val = l.shadows;
            if (ui.checkbox("Shadows", val)) {
                beginSceneEdit();
                l.shadows = val;
                finishSceneEdit("Toggle Shadows");
            }
        }

        if (ui.textInput("lit_hdri", "HDRI Path", l.hdriPath, 256, "(Procedural Sky)"))
            beginSceneEdit();
        if (ui.isTextInputCommitted())
            finishSceneEdit("Edit HDRI Path");

        ui.slider("IBL Intensity", l.iblIntensity, 0.f, 4.f, "%.2f");
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit IBL Intensity");

        ui.slider("IBL Rotation (deg)", l.iblRotationDeg, 0.f, 360.f, "%.1f");
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit IBL Rotation");

        ui.slider("Exposure", l.post.exposure, 0.2f, 3.f, "%.2f");
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Exposure");

        static constexpr std::array<std::string_view, 4> kTM{"Clamp", "Neutral PBR", "ACES",
                                                            "AgX (Filmic)"};
        int tmIdx = std::clamp(int(l.post.toneMap), 0, 3);
        if (ui.dropdown("lit_tm", "Tone Map", tmIdx, kTM)) {
            beginSceneEdit();
            l.post.toneMap = ToneMap(tmIdx);
            finishSceneEdit("Change Tone Map");
        }
        {
            bool val = l.post.bloom;
            if (ui.checkbox("Bloom", val)) {
                beginSceneEdit();
                l.post.bloom = val;
                finishSceneEdit("Toggle Bloom");
            }
        }
        {
            bool val = l.post.ambientOcclusion;
            if (ui.checkbox("Ambient Occlusion", val)) {
                beginSceneEdit();
                l.post.ambientOcclusion = val;
                finishSceneEdit("Toggle SSAO");
            }
        }
    }

    if (ui.collapsingHeader("ch_nav", "Navigation (Recast/Detour)", openNavMesh_)) {
        const bool hasNav = (scene.navMesh && scene.navMesh->valid());
        ui.valueRow("NavMesh Status", hasNav ? "Baked (Valid)" : "Not Baked",
                    hasNav ? ui.theme().success : ui.theme().muted);
        if (ui.button("Bake NavMesh", 0.f, true)) {
            scene.navMesh = NavMesh::bakeFromScene(scene);
            state.bakedNavGrid = scene.navMesh;
            state.showNavGridOverlay = true;
            state.toasts.push(scene.navMesh ? "3D NavMesh baked (Recast/Detour)"
                                            : "NavMesh bake failed (no walkable geo)",
                              2.5f,
                              scene.navMesh ? Vec3{0.22, 0.86, 0.62}
                                            : Vec3{0.92, 0.28, 0.24});
        }
    }
}

void EditorPanels::drawBottomDock(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                  UiRect bounds, EditorPanelActions &act, ProjectWorkspace *ws,
                                  AssetDatabase *assetDb, AssetCache *assets,
                                  TerrainBrushSettings *terrainBrush) {
    ui.registerHitRect(bounds);
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bounds.x, bounds.y, bounds.w, bounds.h, th.panelBg, 0.96f);
    c.rect(bounds.x, bounds.y, bounds.w, 1.f, th.border, std::max(0.20f, th.borderAlpha));

    constexpr float kTabH = 28.f;
    c.rect(bounds.x, bounds.y, bounds.w, kTabH, th.headerBg, 0.96f);
    float tx = bounds.x + 8.f;
    auto tabBtn = [&](const char *id, const std::string &lbl, float w, int idx) {
        if (ui.buttonAt(id, {tx, bounds.y + 3.f, w, kTabH - 6.f}, lbl, state.bottomTab == idx))
            state.bottomTab = idx;
        tx += w + 6.f;
    };
    tabBtn("bt_assets", "ASSETS", 84.f, 0);
    tabBtn("bt_effects", "EFFECTS", 92.f, 1);
    tabBtn("bt_terrain", "TERRAIN", 92.f, 2);
    tabBtn("bt_uides", "UI DESIGNER", 112.f, 3);
    tabBtn("bt_console", "CONSOLE (" + std::to_string(state.consoleLogs.size()) + ")", 118.f, 4);

    UiRect body{bounds.x, bounds.y + kTabH, bounds.w, std::max(1.f, bounds.h - kTabH)};
    if (state.bottomTab == 0)
        drawAssetsTab(ui, scene, state, body, act, ws, assetDb);
    else if (state.bottomTab == 1)
        drawEffectsTab(ui, scene, state, undo, body, ws, assets);
    else if (state.bottomTab == 2)
        drawTerrainTab(ui, scene, state, undo, body, ws, assets, terrainBrush);
    else if (state.bottomTab == 3)
        drawUiDesignerTab(ui, state, body, ws, assetDb);
    else
        drawConsoleTab(ui, state, body);
}

} // namespace sos::editor
