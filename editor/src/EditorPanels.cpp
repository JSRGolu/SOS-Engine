#include "editor/EditorPanels.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "editor/AssetActions.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TimeOfDay.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace sos::editor {
namespace {

float uiTextScale(const UiTheme &th, float bitmapFallback) {
    return th.font ? 1.0f : bitmapFallback;
}

bool containsCaseInsensitive(std::string_view hay, std::string_view needle) {
    if (needle.empty())
        return true;
    auto lower = [](unsigned char c) { return char(std::tolower(c)); };
    for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (lower(static_cast<unsigned char>(hay[i + j])) !=
                lower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

bool isDescendantOf(const Scene &scene, std::uint64_t candidateId, std::uint64_t ancestorId) {
    for (Entity cur = scene.find(candidateId); cur;
         cur = cur.parentId() ? scene.find(cur.parentId()) : Entity{}) {
        if (cur.id() == ancestorId)
            return true;
        if (cur.parentId() == 0)
            break;
    }
    return false;
}

std::string entityBadgeLabel(const Entity &e) {
    const char *tag = "[E] ";
    if (const auto *pl = e.tryGet<PointLightComponent>())
        tag = pl->isSpot() ? "[S] " : "[L] ";
    else if (e.has<ReflectionProbeComponent>())
        tag = "[P] ";
    else if (e.has<ParticleEmitterComponent>())
        tag = "[FX] ";
    else if (e.has<TrailComponent>())
        tag = "[TR] ";
    else if (e.has<TerrainComponent>())
        tag = "[T] ";
    else if (e.has<AudioSourceComponent>())
        tag = "[A] ";
    else if (e.has<MeshComponent>())
        tag = "[M] ";
    return std::string(tag) + e.name();
}

int detectPrimitiveIndex(const MeshComponent &m) {
    if (m.sourceTag == "sphere" || m.asset == PrimitiveFactory::createSphere())
        return 1;
    if (m.sourceTag == "plane" || m.asset == PrimitiveFactory::createPlane())
        return 2;
    if (m.sourceTag == "cylinder" || m.asset == PrimitiveFactory::createCylinder())
        return 3;
    return 0;
}

void assignPrimitive(MeshComponent &m, int idx) {
    switch (idx) {
    case 1:
        m.asset = PrimitiveFactory::createSphere();
        m.sourceTag = "sphere";
        break;
    case 2:
        m.asset = PrimitiveFactory::createPlane();
        m.sourceTag = "plane";
        break;
    case 3:
        m.asset = PrimitiveFactory::createCylinder();
        m.sourceTag = "cylinder";
        break;
    default:
        m.asset = PrimitiveFactory::createCube();
        m.sourceTag = "cube";
        break;
    }
}

std::shared_ptr<MaterialAsset> cloneMaterial(const MaterialPtr &src) {
    return src ? std::make_shared<MaterialAsset>(*src) : std::make_shared<MaterialAsset>();
}

Vec3 assetKindColor(AssetKind k) {
    switch (k) {
    case AssetKind::Folder: return {0.82, 0.68, 0.28};
    case AssetKind::Model: return {0.32, 0.68, 0.96};
    case AssetKind::Texture: return {0.34, 0.84, 0.56};
    case AssetKind::Material: return {0.88, 0.44, 0.82};
    case AssetKind::Audio: return {0.96, 0.62, 0.26};
    case AssetKind::Scene: return {0.94, 0.82, 0.32};
    case AssetKind::Prefab: return {0.42, 0.88, 0.92};
    case AssetKind::UiDoc: return {0.72, 0.56, 0.96};
    default: return {0.62, 0.68, 0.74};
    }
}

std::string shortFileName(std::string_view p) {
    if (p.empty())
        return "None";
    auto s = p.find_last_of("/\\");
    return std::string(s == std::string_view::npos ? p : p.substr(s + 1));
}

} // namespace

std::uint64_t EditorPanels::createEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                         CreateEntityKind kind, std::uint64_t parentId,
                                         const SceneSerializeOptions &opt) {
    std::string baseName = "Empty";
    switch (kind) {
    case CreateEntityKind::Cube: baseName = "Cube"; break;
    case CreateEntityKind::Sphere: baseName = "Sphere"; break;
    case CreateEntityKind::Plane: baseName = "Plane"; break;
    case CreateEntityKind::Cylinder: baseName = "Cylinder"; break;
    case CreateEntityKind::PointLight: baseName = "Point Light"; break;
    case CreateEntityKind::SpotLight: baseName = "Spot Light"; break;
    case CreateEntityKind::ReflectionProbe: baseName = "Reflection Probe"; break;
    case CreateEntityKind::ParticleEmitter: baseName = "Particles"; break;
    case CreateEntityKind::Trail: baseName = "Ribbon Trail"; break;
    case CreateEntityKind::Terrain: baseName = "Terrain"; break;
    case CreateEntityKind::AudioSource: baseName = "Audio Source"; break;
    default: break;
    }

    Entity e = scene.spawn(baseName, {0.0, 0.5, 0.0});
    if (parentId != 0 && scene.find(parentId)) {
        try {
            e.setParent(parentId);
            state.expandedNodes.insert(parentId);
        } catch (...) {
        }
    }
    switch (kind) {
    case CreateEntityKind::Cube: {
        MeshComponent mc;
        assignPrimitive(mc, 0);
        mc.material = std::make_shared<MaterialAsset>();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Sphere: {
        MeshComponent mc;
        assignPrimitive(mc, 1);
        mc.material = std::make_shared<MaterialAsset>();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Plane: {
        e.transform().position = {0.0, 0.0, 0.0};
        e.transform().scale = {6.0, 1.0, 6.0};
        MeshComponent mc;
        assignPrimitive(mc, 2);
        mc.material = MaterialAsset::stone();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Cylinder: {
        MeshComponent mc;
        assignPrimitive(mc, 3);
        mc.material = std::make_shared<MaterialAsset>();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::PointLight:
        e.transform().position = {0.0, 2.5, 0.0};
        e.emplace<PointLightComponent>(Vec3{1.0, 0.90, 0.72}, 3.0f, 10.0f);
        break;
    case CreateEntityKind::SpotLight:
        e.transform().position = {0.0, 3.5, 0.0};
        e.emplace<PointLightComponent>(
            PointLightComponent::spot({1.0, 0.95, 0.85}, 4.5f, 14.0f, {0, -1, 0}));
        break;
    case CreateEntityKind::ReflectionProbe:
        e.transform().position = {0.0, 2.0, 0.0};
        e.emplace<ReflectionProbeComponent>(12.f, 1.f, true);
        break;
    case CreateEntityKind::ParticleEmitter:
        e.transform().position = {0.0, 0.5, 0.0};
        e.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
        break;
    case CreateEntityKind::Trail:
        e.transform().position = {0.0, 1.2, 0.0};
        e.emplace<TrailComponent>();
        break;
    case CreateEntityKind::Terrain: {
        static constexpr int kSizes[4] = {64, 128, 256, 512};
        int sz = kSizes[std::clamp(state.newTerrainSizeIdx, 0, 3)];
        e.transform().position = {0.0, 0.0, 0.0};
        TerrainComponent tc;
        tc.asset = TerrainAsset::createFlat(sz, state.newTerrainCellSize);
        tc.terrainPath = "Assets/Terrain_" + std::to_string(e.id()) + ".sosterrain";
        tc.asset->sourcePath = tc.terrainPath;
        e.emplace<TerrainComponent>(std::move(tc));
        break;
    }
    case CreateEntityKind::AudioSource:
        e.transform().position = {0.0, 1.0, 0.0};
        e.emplace<AudioSourceComponent>();
        break;
    default: break;
    }

    std::uint64_t id = e.id();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, id, opt.assetRoot);
    if (state.mode == EditorMode::Edit)
        undo.pushAlreadyExecuted(std::make_unique<CreateEntityCommand>(
            "Create " + baseName, std::move(sub), id, parentId, opt));
    state.selectedId = id;
    return id;
}

std::uint64_t EditorPanels::duplicateEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                            std::uint64_t entityId,
                                            const SceneSerializeOptions &opt) {
    Entity src = scene.find(entityId);
    if (!src)
        return 0;
    std::string srcName = src.name();
    std::uint64_t parentId = src.parentId();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, entityId, opt.assetRoot);
    SceneSerializeOptions dupOpt = opt;
    dupOpt.preserveIds = false;
    std::uint64_t newId = SceneSerializer::deserializeEntitySubtree(sub, scene, parentId, dupOpt);
    if (Entity ne = scene.find(newId)) {
        ne.name() += " Copy";
        ne.transform().position.x += 0.6f;
        std::string newSub = SceneSerializer::serializeEntitySubtree(scene, newId, opt.assetRoot);
        if (state.mode == EditorMode::Edit)
            undo.pushAlreadyExecuted(std::make_unique<CreateEntityCommand>(
                "Duplicate " + srcName, std::move(newSub), newId, parentId, opt));
        state.selectedId = newId;
    }
    return newId;
}

bool EditorPanels::deleteEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                std::uint64_t entityId, const SceneSerializeOptions &opt) {
    Entity e = scene.find(entityId);
    if (!e)
        return false;
    std::string name = e.name();
    std::uint64_t parentId = e.parentId();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, entityId, opt.assetRoot);
    if (state.mode == EditorMode::Edit) {
        undo.pushAndExecute(std::make_unique<DeleteSubtreeCommand>(
                                "Delete " + name, std::move(sub), entityId, parentId, opt),
                            scene);
    } else {
        e.destroy();
        scene.flushDestroyed();
    }
    if (state.selectedId == entityId || !scene.find(state.selectedId))
        state.selectedId = 0;
    return true;
}

bool EditorPanels::reparentEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                  std::uint64_t entityId, std::uint64_t newParentId) {
    Entity e = scene.find(entityId);
    if (!e || e.parentId() == newParentId)
        return false;
    if (newParentId != 0 && (newParentId == entityId || isDescendantOf(scene, newParentId, entityId)))
        return false;
    std::uint64_t oldParent = e.parentId();
    TransformComponent oldLocal = e.transform();
    TransformComponent newLocal = computeReparentedLocalTransform(scene, e, newParentId);
    if (state.mode == EditorMode::Edit) {
        undo.pushAndExecute(
            std::make_unique<ReparentCommand>(entityId, oldParent, oldLocal, newParentId, newLocal),
            scene);
    } else {
        try {
            e.setParent(newParentId);
            e.transform() = newLocal;
        } catch (...) {
            return false;
        }
    }
    if (newParentId != 0)
        state.expandedNodes.insert(newParentId);
    return true;
}

EditorPanelActions EditorPanels::draw(UiContext &ui, Scene &scene, EditorState &state,
                                      UndoStack &undo, const EditorCamera &edCam,
                                      ProjectWorkspace *ws, AssetDatabase *assetDb,
                                      AssetCache *assets, TerrainBrushSettings *terrainBrush) {
    EditorPanelActions act{};
    ui.theme() = state.resolvedTheme();
    act.dock = UiDockLayout::update(ui, state.dock);

    // Emit the center live HDR 3D viewport texture on slot 1 when in 3D Scene View mode.
    if (state.centerMode == 0) {
        ui.canvas().externalTexture(act.dock.center.x, act.dock.center.y, act.dock.center.w,
                                    act.dock.center.h, 1);
    } else {
        ui.canvas().rect(act.dock.center.x, act.dock.center.y, act.dock.center.w,
                         act.dock.center.h, {0.07, 0.08, 0.10}, 1.f);
    }

    drawViewportChrome(ui, state, act.dock.center, act);
    if (state.dock.showLeft && act.dock.left.w > 1.f)
        drawHierarchy(ui, scene, state, undo, act.dock.left, act, ws, assets);
    if (state.dock.showRight && act.dock.right.w > 1.f)
        drawInspector(ui, scene, state, undo, edCam, act.dock.right, act, ws, assets);
    if (state.dock.showBottom && act.dock.bottom.h > 1.f)
        drawBottomDock(ui, scene, state, undo, act.dock.bottom, act, ws, assetDb, assets,
                       terrainBrush);
    drawToolbar(ui, state, undo, act);
    drawStatusBar(ui, scene, state, undo, ws, act.dock.statusBar);
    drawMenuBar(ui, scene, state, undo, act, ws, assets);

    state.toasts.draw(ui, UiAnchor::BottomRight, 14.f, state.dock.statusBarHeight + 12.f);
    drawModals(ui, state, act);
    return act;
}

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
        if (ui.menuItem("Point Light"))
            createEntity(scene, undo, state, CreateEntityKind::PointLight, 0, opt);
        if (ui.menuItem("Spot Light"))
            createEntity(scene, undo, state, CreateEntityKind::SpotLight, 0, opt);
        if (ui.menuItem("Reflection Probe"))
            createEntity(scene, undo, state, CreateEntityKind::ReflectionProbe, 0, opt);
        if (ui.menuItem("Particle Emitter"))
            createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter, 0, opt);
        if (ui.menuItem("Ribbon Trail"))
            createEntity(scene, undo, state, CreateEntityKind::Trail, 0, opt);
        if (ui.menuItem("Blank Terrain"))
            createEntity(scene, undo, state, CreateEntityKind::Terrain, 0, opt);
        if (ui.menuItem("Audio Source"))
            createEntity(scene, undo, state, CreateEntityKind::AudioSource, 0, opt);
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
        if (ui.menuItem("Debug: Probe Bounds", {}, true, state.showProbesOverlay))
            state.showProbesOverlay = !state.showProbesOverlay;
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

void EditorPanels::drawHierarchyNode(UiContext &ui, Scene &scene, EditorState &state,
                                     UndoStack &undo, std::uint64_t entityId, int depth,
                                     EditorPanelActions &act, const ProjectWorkspace *ws,
                                     AssetCache *assets) {
    Entity e = scene.find(entityId);
    if (!e)
        return;

    bool hasKids = !e.children().empty();
    bool expanded = state.expandedNodes.count(entityId) > 0;
    std::string label = entityBadgeLabel(e);

    ui.pushId(int(entityId & 0x7FFFFFFFull));
    auto res = ui.treeNode("tn", label, depth, hasKids, expanded, state.selectedId == entityId);
    ui.beginDragSource("h_drag", res.rect,
                       {"hierarchy:entity", std::to_string(entityId), e.name()});
    if (auto dropped = ui.acceptDragDrop(res.rect, "hierarchy:entity")) {
        try {
            std::uint64_t draggedId = std::stoull(dropped->data);
            if (draggedId != entityId)
                reparentEntity(scene, undo, state, draggedId, entityId);
        } catch (...) {
        }
    }
    ui.popId();

    if (hasKids) {
        if (expanded)
            state.expandedNodes.insert(entityId);
        else
            state.expandedNodes.erase(entityId);
    }
    if (res.clicked)
        state.selectedId = entityId;
    if (res.doubleClicked) {
        state.selectedId = entityId;
        act.requestFocusSelected = true;
    }
    if (res.rightClicked) {
        state.selectedId = entityId;
        state.hierarchyCtxOpen = true;
        state.hierarchyCtxEntity = entityId;
        state.hierarchyCtxRect = {ui.input().mouseX, ui.input().mouseY, 184.f, 166.f};
    }

    if (res.open) {
        auto childSpan = e.children();
        std::vector<std::uint64_t> kids(childSpan.begin(), childSpan.end());
        for (auto cid : kids)
            drawHierarchyNode(ui, scene, state, undo, cid, depth + 1, act, ws, assets);
    }
}

void EditorPanels::drawHierarchy(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                 UiRect bounds, EditorPanelActions &act, const ProjectWorkspace *ws,
                                 AssetCache *assets) {
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    if (!ui.beginPanel("p_hierarchy", bounds.x, bounds.y, bounds.w, bounds.h, "HIERARCHY", 0.f,
                       &state.hierarchyScroll, UiPanelMode::Interactive))
        return;

    // Dropping an entity onto the HIERARCHY title bar unparents it to Root!
    UiRect rootDropRect{bounds.x + 4.f, bounds.y + 2.f, bounds.w - 8.f, 30.f};
    if (auto dropped = ui.acceptDragDrop(rootDropRect, "hierarchy:entity")) {
        try {
            std::uint64_t draggedId = std::stoull(dropped->data);
            reparentEntity(scene, undo, state, draggedId, 0);
        } catch (...) {
        }
    }

    ui.textInput("h_search", {}, state.hierarchySearch, 48, "Filter entities...");
    static constexpr std::array<std::string_view, 12> kCreateOpts{
        "+ Add Entity...", "Cube",        "Sphere",           "Plane",           "Cylinder",
        "Point Light",     "Spot Light",  "Reflection Probe", "Particle Emitter", "Ribbon Trail",
        "Blank Terrain",   "Audio Source"};
    int createChoice = 0;
    if (ui.dropdown("h_create", {}, createChoice, kCreateOpts) && createChoice > 0) {
        createEntity(scene, undo, state, CreateEntityKind(createChoice), state.selectedId, opt);
    }
    ui.separator();

    std::vector<std::uint64_t> list;
    for (const auto &ep : scene.entities()) {
        if (!ep.active())
            continue;
        if (!state.hierarchySearch.empty()) {
            if (containsCaseInsensitive(ep.name(), state.hierarchySearch))
                list.push_back(ep.id());
        } else if (ep.parentId() == 0) {
            list.push_back(ep.id());
        }
    }

    for (auto id : list) {
        if (!state.hierarchySearch.empty()) {
            Entity e = scene.find(id);
            if (!e)
                continue;
            bool dummy = false;
            ui.pushId(int(id & 0x7FFFFFFFull));
            auto res = ui.treeNode("tn_f", entityBadgeLabel(e), 0, false, dummy,
                                   state.selectedId == id);
            ui.popId();
            if (res.clicked)
                state.selectedId = id;
            if (res.doubleClicked) {
                state.selectedId = id;
                act.requestFocusSelected = true;
            }
        } else {
            drawHierarchyNode(ui, scene, state, undo, id, 0, act, ws, assets);
        }
    }

    ui.endPanel();

    if (state.hierarchyCtxOpen) {
        if (ui.beginPopup("h_ctx", state.hierarchyCtxRect, &state.hierarchyCtxOpen)) {
            std::uint64_t target = state.hierarchyCtxEntity;
            if (ui.button("Create Child Cube")) {
                createEntity(scene, undo, state, CreateEntityKind::Cube, target, opt);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Duplicate")) {
                duplicateEntity(scene, undo, state, target, opt);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Save as Prefab")) {
                act.requestSavePrefabEntity = target;
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Unparent to Root")) {
                reparentEntity(scene, undo, state, target, 0);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Delete")) {
                deleteEntity(scene, undo, state, target, opt);
                state.hierarchyCtxOpen = false;
            }
            ui.endPopup();
        }
    }
}

void EditorPanels::drawViewportChrome(UiContext &ui, EditorState &state, UiRect vp,
                                      EditorPanelActions &act) {
    // Accept asset drag-and-drop onto the 3D Scene Viewport!
    if (state.mode == EditorMode::Edit) {
        const char *vpTypes[] = {"asset:model", "asset:prefab", "asset:material", "asset:audio"};
        for (const char *t : vpTypes) {
            if (auto dropped = ui.acceptDragDrop(vp, t, true)) {
                act.viewportDrop = std::move(*dropped);
                act.viewportDropX = ui.input().mouseX - vp.x;
                act.viewportDropY = ui.input().mouseY - vp.y;
                break;
            }
        }
    }

    auto &c = ui.canvas();
    const auto &th = ui.theme();
    const bool playing = state.mode != EditorMode::Edit;
    const bool paused = state.mode == EditorMode::Paused;

    if (playing) {
        Vec3 borderCol = paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56};
        c.roundedRect(vp.x + 1.f, vp.y + 1.f, std::max(0.f, vp.w - 2.f), std::max(0.f, vp.h - 2.f),
                      {0, 0, 0}, 0.f, 0.f, 3.f, borderCol, 0.92f);
    }

    std::string chip;
    if (state.mode == EditorMode::Edit) {
        chip = "SCENE VIEW  |  RMB+WASD Fly  Alt+LMB Orbit  MMB Pan  F Focus  |  Drop Assets Here";
    } else if (paused) {
        chip = "PLAY MODE (PAUSED)  |  Inspect Live Scene  |  F5 Stop";
    } else {
        chip = "PLAY MODE  |  Esc Release Cursor  |  F5 Stop";
    }
    const float ts = uiTextScale(th, 1.15f);
    const float chipW =
        std::min(vp.w - 260.f, HudCanvas::measureTextWidth(chip, ts, th.font) + 22.f);
    c.roundedRect(vp.x + 10.f, vp.y + 10.f, chipW, 24.f, th.panelBg, 0.78f, 4.f, 1.f,
                  playing ? (paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56}) : th.border,
                  playing ? 0.85f : 0.28f);
    c.textAligned(vp.x + 18.f, vp.y + 10.f, chipW - 16.f, 24.f, chip, ts, th.text,
                  TextAlign::Start, TextAlign::Center, 0.95f, th.font);

    // Blender-style 4-mode Viewport Shading switcher (top-right of 3D viewport)
    if (vp.w > 340.f) {
        static constexpr std::array<std::pair<const char *, ViewportShadingMode>, 4> kModes{{
            {"Wire", ViewportShadingMode::Wireframe},
            {"Solid", ViewportShadingMode::Solid},
            {"LookDev", ViewportShadingMode::MaterialPreview},
            {"Render", ViewportShadingMode::Rendered},
        }};
        float bx = vp.x + vp.w - 10.f - 4.f * 58.f - 3.f * 4.f;
        float by = vp.y + 10.f;
        for (int i = 0; i < 4; ++i) {
            bool active = (state.shadingMode == kModes[i].second);
            std::string bid = "vp_shade_" + std::to_string(i);
            if (ui.buttonAt(bid, {bx, by, 58.f, 24.f}, kModes[i].first, active)) {
                state.shadingMode = kModes[i].second;
                state.wireframe = (state.shadingMode == ViewportShadingMode::Wireframe);
            }
            bx += 62.f;
        }
    }
}

void EditorPanels::drawInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                 const EditorCamera &edCam, UiRect bounds, EditorPanelActions &act,
                                 const ProjectWorkspace *ws, AssetCache *assets) {
    Entity sel = state.selectedId ? scene.find(state.selectedId) : Entity{};
    if (state.selectedId && !sel)
        state.selectedId = 0;

    std::string title = sel ? "INSPECTOR" : "SCENE SETTINGS";
    if (!ui.beginPanel("p_inspector", bounds.x, bounds.y, bounds.w, bounds.h, title, 0.f,
                       &state.inspectorScroll, UiPanelMode::Interactive))
        return;

    if (sel)
        drawEntityInspector(ui, scene, sel, state, undo, act, ws, assets);
    else
        drawSceneInspector(ui, scene, state, undo, edCam);

    ui.endPanel();
}

void EditorPanels::drawEntityInspector(UiContext &ui, Scene &scene, Entity e, EditorState &state,
                                       UndoStack &undo, EditorPanelActions &act,
                                       const ProjectWorkspace *ws, AssetCache *assets) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    const std::string_view assetRoot = ws ? std::string_view(ws->rootDir()) : std::string_view{};

    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != e.id())) {
            editingEntity_ = true;
            editEntityId_ = e.id();
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(e, assetRoot);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == e.id()) {
            std::string after = SceneSerializer::serializeEntity(e, assetRoot);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), e.id(), std::move(editBeforeEntityJson_), std::move(after),
                    opt));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(e, assetRoot);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), e.id(), before, std::move(after), opt));
        }
    };

    auto checkboxWithUndo = [&](std::string_view lbl, bool &field, std::string undoLbl) {
        bool val = field;
        if (ui.checkbox(lbl, val)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            field = val;
            commitDiscrete(std::move(undoLbl), before);
        }
    };
    auto textInputWithUndo = [&](std::string_view idStr, std::string_view lbl, std::string &field,
                                 std::size_t maxLen, std::string_view ph, std::string undoLbl) {
        std::string prevVal = field;
        if (ui.textInput(idStr, lbl, field, maxLen, ph) && recordUndo) {
            if (!editingEntity_ || editEntityId_ != e.id()) {
                std::string curVal = std::move(field);
                field = std::move(prevVal);
                beginContinuous();
                field = std::move(curVal);
            }
        }
        if (ui.isTextInputCommitted())
            finishContinuous(std::move(undoLbl));
    };

    ui.valueRow("Entity ID", "#" + std::to_string(e.id()), ui.theme().accent);

    textInputWithUndo("ins_name", "Name", e.name(), 64, "Entity", "Rename Entity");

    std::vector<std::uint64_t> parentIds{0};
    std::vector<std::string> parentLabels{"None (Root)"};
    int curParentIdx = 0;
    for (const auto &ep : scene.entities()) {
        if (!ep.active() || ep.id() == e.id() || isDescendantOf(scene, ep.id(), e.id()))
            continue;
        if (ep.id() == e.parentId())
            curParentIdx = int(parentIds.size());
        parentIds.push_back(ep.id());
        parentLabels.push_back(ep.name() + " (#" + std::to_string(ep.id()) + ")");
    }
    std::vector<std::string_view> parentViews;
    parentViews.reserve(parentLabels.size());
    for (const auto &s : parentLabels)
        parentViews.push_back(s);
    if (ui.dropdown("ins_parent", "Parent", curParentIdx, parentViews)) {
        reparentEntity(scene, undo, state, e.id(), parentIds[std::size_t(curParentIdx)]);
    }

    if (ws && ws->isOpen()) {
        if (ui.button("Save as Prefab"))
            act.requestSavePrefabEntity = e.id();
    }

    ui.separator();

    // --- Transform ---
    if (ui.collapsingHeader("ch_tr", "Transform", openTransform_)) {
        auto &tr = e.transform();
        ui.vec3Field("tr_pos", "Position", tr.position, 0.05f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Move Entity");

        constexpr double kRadToDeg = 180.0 / pi;
        constexpr double kDegToRad = pi / 180.0;
        const Vec3 eulerRad = tr.orientation ? quatToEuler(*tr.orientation) : tr.rotation;
        Vec3 rotDeg{float(eulerRad.x * kRadToDeg), float(eulerRad.y * kRadToDeg),
                    float(eulerRad.z * kRadToDeg)};
        if (ui.vec3Field("tr_rot", "Rotation (deg)", rotDeg, 0.5f, 0.f)) {
            tr.rotation = {float(rotDeg.x * kDegToRad), float(rotDeg.y * kDegToRad),
                           float(rotDeg.z * kDegToRad)};
            tr.orientation.reset();
        }
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Rotate Entity");

        ui.vec3Field("tr_scl", "Scale", tr.scale, 0.02f, 1.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Scale Entity");

        if (ui.button("Reset Transform")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            tr.position = {};
            tr.rotation = {};
            tr.scale = {1, 1, 1};
            tr.orientation.reset();
            commitDiscrete("Reset Transform", before);
        }
    }

    // --- Mesh & 6-Channel PBR Material ---
    if (auto *meshComp = e.tryGet<MeshComponent>();
        meshComp && ui.collapsingHeader("ch_mesh", "Mesh & Material", openMesh_)) {
        auto &m = *meshComp;
        if (m.sourceTag.rfind("asset:", 0) == 0) {
            ui.valueRow("Model Mesh", shortFileName(m.sourceTag.substr(6)), ui.theme().accent);
        } else {
            static constexpr std::array<std::string_view, 4> kPrims{"Cube", "Sphere", "Plane",
                                                                    "Cylinder"};
            int primIdx = detectPrimitiveIndex(m);
            if (ui.dropdown("m_prim", "Primitive", primIdx, kPrims)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                assignPrimitive(m, primIdx);
                commitDiscrete("Change Primitive", before);
            }
        }
        checkboxWithUndo("Visible", m.visible, "Toggle Visible");
        checkboxWithUndo("Casts Shadow", m.castsShadow, "Toggle Shadow");
        checkboxWithUndo("Double Sided", m.doubleSided, "Toggle Double Sided");
        ui.colorPicker("m_tint", "Tint", m.tint);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Tint");

        ui.dragFloat("m_em", "Emission", m.emission, 0.05f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Emission");

        ui.dragFloat("m_maxd", "Max Draw Dist", m.maxDrawDistance, 0.5f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Draw Dist");

        // Material Asset drop slot (.sosmat.json)
        if (ws && assets) {
            UiRect matSlot = ui.allocateRect(0.f, 26.f);
            std::string matLbl =
                (m.material && !m.material->sourcePath.empty())
                    ? shortFileName(m.material->sourcePath)
                    : "Drop .sosmat.json here";
            ui.canvas().roundedRect(matSlot.x, matSlot.y, matSlot.w, matSlot.h,
                                    ui.theme().controlBg, 0.9f, 4.f, 1.f, ui.theme().border, 0.3f);
            ui.canvas().textAligned(matSlot.x + 8.f, matSlot.y, matSlot.w - 16.f, matSlot.h,
                                    "Mat Asset: " + matLbl, uiTextScale(ui.theme(), 1.1f),
                                    ui.theme().accent, TextAlign::Start, TextAlign::Center, 0.95f,
                                    ui.theme().font);
            if (auto dropped = ui.acceptDragDrop(matSlot, "asset:material")) {
                AssetActions::applyMaterialAssetToEntity(scene, undo, state, *ws, *assets, e.id(),
                                                         dropped->data);
            }
        }

        if (!m.material) {
            if (ui.button("+ Create PBR Material")) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                m.material = std::make_shared<MaterialAsset>();
                commitDiscrete("Add Material", before);
            }
        } else if (ui.collapsingHeader("ch_mat", "PBR Material", openMaterial_)) {
            auto mat = cloneMaterial(m.material);
            bool matMutated = false;

            static constexpr std::array<std::string_view, 7> kPresets{
                "Apply Preset...", "Stone", "Grass", "Metal", "Water", "Glass", "Hologram"};
            int presetIdx = 0;
            if (ui.dropdown("mat_pre", "Preset", presetIdx, kPresets) && presetIdx > 0) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                switch (presetIdx) {
                case 1: m.material = MaterialAsset::stone(); break;
                case 2: m.material = MaterialAsset::grass(); break;
                case 3: m.material = MaterialAsset::metal(); break;
                case 4: m.material = MaterialAsset::water(); break;
                case 5: m.material = MaterialAsset::glass(); break;
                case 6: m.material = MaterialAsset::hologram(); break;
                default: break;
                }
                commitDiscrete("Material Preset", before);
                mat = cloneMaterial(m.material);
            }

            if (ui.colorPicker("mat_base", "Base Color", mat->baseColor))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool baseFin = ui.lastItemEditFinished();

            if (ui.slider("Roughness", mat->roughness, 0.04f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool rghFin = ui.lastItemEditFinished();

            if (ui.slider("Metallic", mat->metallic, 0.f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool metFin = ui.lastItemEditFinished();

            if (ui.dragFloat("mat_em", "Mat Emission", mat->emission, 0.05f, 0.f, 50.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool emFin = ui.lastItemEditFinished();

            if (ui.colorPicker("mat_ec", "Emissive Color", mat->emissiveColor))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool ecFin = ui.lastItemEditFinished();

            if (ui.dragFloat("mat_uv", "UV Scale", mat->uvScale, 0.05f, 0.05f, 50.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool uvFin = ui.lastItemEditFinished();

            static constexpr std::array<std::string_view, 8> kTexNames{
                "None", "Stone", "DirtRoad", "Grass", "CliffRock", "Brick", "Metal", "Checker"};
            int texIdx = int(mat->texture);
            if (ui.dropdown("mat_tex", "Procedural Tex", texIdx, kTexNames)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                mat->texture = ProceduralTexture(texIdx);
                m.material = mat;
                commitDiscrete("Change Texture", before);
            }
            {
                bool val = mat->proceduralRelief;
                if (ui.checkbox("Procedural Relief", val)) {
                    std::string before = recordUndo ? SceneSerializer::serializeEntity(e, assetRoot)
                                                    : std::string{};
                    mat->proceduralRelief = val;
                    m.material = mat;
                    commitDiscrete("Toggle Relief", before);
                }
            }
            {
                bool val = mat->triplanar;
                if (ui.checkbox("Triplanar", val)) {
                    std::string before = recordUndo ? SceneSerializer::serializeEntity(e, assetRoot)
                                                    : std::string{};
                    mat->triplanar = val;
                    m.material = mat;
                    commitDiscrete("Toggle Triplanar", before);
                }
            }
            {
                bool val = mat->planarReflection;
                if (ui.checkbox("Planar Water", val)) {
                    std::string before = recordUndo ? SceneSerializer::serializeEntity(e, assetRoot)
                                                    : std::string{};
                    mat->planarReflection = val;
                    m.material = mat;
                    commitDiscrete("Toggle Planar Water", before);
                }
            }
            {
                bool val = mat->metallicRoughnessPacked;
                if (ui.checkbox("Packed MR Map", val)) {
                    std::string before = recordUndo ? SceneSerializer::serializeEntity(e, assetRoot)
                                                    : std::string{};
                    mat->metallicRoughnessPacked = val;
                    m.material = mat;
                    commitDiscrete("Toggle Packed MR", before);
                }
            }

            if (ui.slider("Normal Strength", mat->normalStrength, 0.f, 2.5f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool nsFin = ui.lastItemEditFinished();

            if (ui.slider("Height Scale", mat->heightScale, 0.f, 0.1f, "%.3f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool hsFin = ui.lastItemEditFinished();

            if (ui.slider("AO Strength", mat->aoStrength, 0.f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool aoFin = ui.lastItemEditFinished();

            static constexpr std::array<std::string_view, 3> kAlpha{"Opaque", "Mask", "Blend"};
            int aIdx = int(mat->alphaMode);
            if (ui.dropdown("mat_am", "Alpha Mode", aIdx, kAlpha)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                mat->alphaMode = AlphaMode(aIdx);
                m.material = mat;
                commitDiscrete("Alpha Mode", before);
            }
            if (mat->alphaMode == AlphaMode::Blend) {
                if (ui.slider("Opacity", mat->opacity, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                if (ui.lastItemEditFinished()) {
                    m.material = mat;
                    finishContinuous("Edit Opacity");
                }
            }

            if (matMutated)
                m.material = mat;
            if (baseFin || rghFin || metFin || emFin || ecFin || uvFin || nsFin || hsFin || aoFin)
                finishContinuous("Edit Material");

            // 6-Channel PBR Texture Drop Slots (Milestone 2!)
            if (ws && assets && ui.collapsingHeader("ch_txs", "6-Channel PBR Maps", openTexSlots_)) {
                struct SlotDef {
                    const char *id;
                    const char *name;
                    MaterialTextureSlot slot;
                    const TextureImagePtr *tex;
                };
                const SlotDef slots[6] = {
                    {"tx_alb", "Albedo", MaterialTextureSlot::Albedo, &m.material->customAlbedo},
                    {"tx_nrm", "Normal", MaterialTextureSlot::Normal, &m.material->customNormal},
                    {"tx_hgt", "Height", MaterialTextureSlot::Height, &m.material->customHeight},
                    {"tx_rgh", "Rough/MR", MaterialTextureSlot::Roughness, &m.material->customRoughness},
                    {"tx_ao", "AO", MaterialTextureSlot::Ao, &m.material->customAo},
                    {"tx_ems", "Emissive", MaterialTextureSlot::Emissive, &m.material->customEmissive},
                };
                for (const auto &sd : slots) {
                    UiRect sr = ui.allocateRect(0.f, 24.f);
                    float clearW = (*sd.tex) ? 42.f : 0.f;
                    UiRect dropR{sr.x, sr.y, std::max(40.f, sr.w - clearW - (clearW > 0 ? 4.f : 0.f)),
                                 sr.h};
                    ui.canvas().roundedRect(dropR.x, dropR.y, dropR.w, dropR.h,
                                            ui.theme().controlBg, 0.9f, 3.f, 1.f, ui.theme().border,
                                            0.25f);
                    std::string val = (*sd.tex)
                                          ? ((*sd.tex)->sourcePath.empty()
                                                 ? "(Embedded)"
                                                 : shortFileName((*sd.tex)->sourcePath))
                                          : "Drop Texture";
                    ui.canvas().textAligned(dropR.x + 6.f, dropR.y, dropR.w - 12.f, dropR.h,
                                            std::string(sd.name) + ": " + val, 1.05f,
                                            (*sd.tex) ? ui.theme().text : ui.theme().muted,
                                            TextAlign::Start, TextAlign::Center, 0.95f,
                                            ui.theme().font);
                    if (auto dropped = ui.acceptDragDrop(dropR, "asset:texture")) {
                        AssetActions::assignTextureToMaterialSlot(scene, undo, state, *ws, *assets,
                                                                  e.id(), sd.slot, dropped->data);
                    }
                    if (*sd.tex) {
                        ui.pushId(sd.id);
                        if (ui.buttonAt("clr", {dropR.x + dropR.w + 4.f, sr.y, clearW, sr.h}, "Clr")) {
                            AssetActions::assignTextureToMaterialSlot(scene, undo, state, *ws,
                                                                      *assets, e.id(), sd.slot, {});
                        }
                        ui.popId();
                    }
                }
            }

            if (ws && ws->isOpen()) {
                if (ui.button("Save Material Asset (.sosmat)"))
                    act.requestSaveMaterialEntity = e.id();
            }
        }

        if (ui.button("Remove Mesh")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<MeshComponent>();
            commitDiscrete("Remove Mesh", before);
        }
    }

    // --- Point / Spot Light ---
    if (auto *plPtr = e.tryGet<PointLightComponent>();
        plPtr && ui.collapsingHeader("ch_light", "Point / Spot Light", openLight_)) {
        auto &pl = *plPtr;
        bool isSpot = pl.isSpot();
        if (ui.toggle("Spotlight Mode", isSpot)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            if (isSpot)
                pl = PointLightComponent::spot(pl.color, pl.intensity, pl.range, {0, -1, 0});
            else {
                pl.innerConeCos = -2.f;
                pl.outerConeCos = -2.f;
            }
            commitDiscrete("Toggle Spotlight", before);
        }
        ui.colorPicker("pl_col", "Color", pl.color);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Color");

        ui.dragFloat("pl_int", "Intensity", pl.intensity, 0.1f, 0.f, 100.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Intensity");

        ui.dragFloat("pl_rng", "Range", pl.range, 0.2f, 0.5f, 200.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Range");

        if (pl.isSpot()) {
            ui.vec3Field("pl_dir", "Direction", pl.direction, 0.05f, 0.f);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) {
                pl.direction = unit(pl.direction, {0, -1, 0});
                finishContinuous("Edit Spot Direction");
            }
            float innerDeg =
                float(std::acos(std::clamp(double(pl.innerConeCos), -1.0, 1.0)) * 180.0 / pi);
            float outerDeg =
                float(std::acos(std::clamp(double(pl.outerConeCos), -1.0, 1.0)) * 180.0 / pi);
            if (ui.slider("Inner Deg", innerDeg, 2.f, 80.f, "%.1f"))
                pl.innerConeCos = float(std::cos(double(innerDeg) * pi / 180.0));
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Spot Inner");
            if (ui.slider("Outer Deg", outerDeg, innerDeg + 1.f, 88.f, "%.1f"))
                pl.outerConeCos = float(std::cos(double(outerDeg) * pi / 180.0));
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Spot Outer");
        }
        if (ui.button("Remove Light")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<PointLightComponent>();
            commitDiscrete("Remove Light", before);
        }
    }

    // --- Collider ---
    if (auto *colPtr = e.tryGet<ColliderComponent>();
        colPtr && ui.collapsingHeader("ch_col", "Collider", openCollider_)) {
        auto &col = *colPtr;
        static constexpr std::array<std::string_view, 3> kShapes{"Box", "Sphere", "Capsule"};
        int sIdx = int(col.shape);
        if (ui.dropdown("col_shp", "Shape", sIdx, kShapes)) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            col.shape = Shape(sIdx);
            commitDiscrete("Change Collider Shape", before);
        }
        if (col.shape == Shape::Box) {
            ui.vec3Field("col_h", "Half Extents", col.half, 0.05f, 0.5f);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Collider Half");
        } else {
            float rad = float(col.radius);
            if (ui.dragFloat("col_r", "Radius", rad, 0.02f, 0.02f, 100.f, "%.2f"))
                col.radius = double(rad);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Collider Radius");
            if (col.shape == Shape::Capsule) {
                float seg = float(col.segment);
                if (ui.dragFloat("col_s", "Half Segment", seg, 0.02f, 0.f, 100.f, "%.2f"))
                    col.segment = double(seg);
                if (ui.lastItemEditStarted()) beginContinuous();
                if (ui.lastItemEditFinished()) finishContinuous("Edit Capsule Segment");
            }
        }
        checkboxWithUndo("Is Trigger", col.isTrigger, "Toggle Trigger");
        if (ui.button("Remove Collider")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ColliderComponent>();
            commitDiscrete("Remove Collider", before);
        }
    }

    // --- RigidBody ---
    if (auto *rbPtr = e.tryGet<RigidBodyComponent>();
        rbPtr && ui.collapsingHeader("ch_rb", "RigidBody", openBody_)) {
        auto &rb = *rbPtr;
        static constexpr std::array<std::string_view, 3> kMotionTypes{"Static", "Kinematic",
                                                                        "Dynamic"};
        int motionIdx = std::clamp(int(rb.motion), 0, 2);
        if (ui.dropdown("rb_motion", "Motion Type", motionIdx, kMotionTypes)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            rb.motion = MotionType(motionIdx);
            if (rb.motion == MotionType::Dynamic)
                rb.mass = std::max(0.001f, rb.mass);
            rb.inverseMass =
                (rb.motion == MotionType::Dynamic && rb.mass > 0.f) ? (1.0 / double(rb.mass)) : 0.0;
            commitDiscrete("Change Motion Type", before);
        }
        if (rb.motion == MotionType::Dynamic) {
            float mass = std::max(0.001f, rb.mass);
            if (ui.dragFloat("rb_m", "Mass", mass, 0.1f, 0.001f, 10000.f, "%.3f")) {
                rb.mass = std::max(0.001f, mass);
                rb.inverseMass =
                    (rb.motion == MotionType::Dynamic && rb.mass > 0.f)
                        ? (1.0 / double(rb.mass))
                        : 0.0;
            }
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Mass");
        }
        float grav = float(rb.gravity), fric = float(rb.friction), rest = float(rb.restitution);
        if (ui.dragFloat("rb_g", "Gravity Scale", grav, 0.05f, -5.f, 10.f, "%.2f"))
            rb.gravity = double(grav);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Gravity");

        if (ui.slider("Friction", fric, 0.f, 1.f, "%.2f"))
            rb.friction = double(fric);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Friction");

        if (ui.slider("Restitution", rest, 0.f, 1.f, "%.2f"))
            rb.restitution = double(rest);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Restitution");

        char velBuf[64]{};
        std::snprintf(velBuf, sizeof(velBuf), "%.1f, %.1f, %.1f", rb.velocity.x, rb.velocity.y,
                      rb.velocity.z);
        ui.valueRow("Velocity", velBuf, ui.theme().muted);
        ui.valueRow("Grounded", rb.grounded ? "Yes" : "No",
                    rb.grounded ? ui.theme().success : ui.theme().muted);

        if (ui.button("Remove RigidBody")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<RigidBodyComponent>();
            commitDiscrete("Remove RigidBody", before);
        }
    }

    // --- Reflection Probe ---
    if (auto *rpPtr = e.tryGet<ReflectionProbeComponent>();
        rpPtr && ui.collapsingHeader("ch_rp", "Reflection Probe", openProbe_)) {
        auto &rp = *rpPtr;
        ui.valueRow("Cubemap", "64x64 IBL", ui.theme().muted);
        ui.dragFloat("rp_r", "Radius", rp.radius, 0.25f, 1.f, 200.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) {
            rp.dirty = true;
            finishContinuous("Edit Probe Radius");
        }
        ui.slider("Intensity", rp.intensity, 0.f, 3.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Probe Intensity");
        if (ui.button("Rebake Cubemap"))
            rp.dirty = true;
        if (ui.button("Remove Probe")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ReflectionProbeComponent>();
            commitDiscrete("Remove Probe", before);
        }
    }

    // --- Particle Emitter ---
    if (auto *ptPtr = e.tryGet<ParticleEmitterComponent>();
        ptPtr && ui.collapsingHeader("ch_pt", "Particle Emitter", openParticles_)) {
        auto &pt = *ptPtr;
        static constexpr std::array<std::string_view, 7> kPtPre{
            "Preset...", "Fire", "Smoke", "Sparks", "Fireflies", "Rain", "Magic Aura"};
        int pIdx = 0;
        if (ui.dropdown("pt_pre", "Preset", pIdx, kPtPre) && pIdx > 0) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            if (pIdx == 1) pt = ParticleEmitterComponent::fire();
            else if (pIdx == 2) pt = ParticleEmitterComponent::smoke();
            else if (pIdx == 3) pt = ParticleEmitterComponent::sparks();
            else if (pIdx == 4) pt = ParticleEmitterComponent::fireflies();
            else if (pIdx == 5) pt = ParticleEmitterComponent::rain();
            else if (pIdx == 6) pt = ParticleEmitterComponent::magicAura();
            commitDiscrete("Particle Preset", before);
        }
        checkboxWithUndo("Playing", pt.playing, "Toggle Particles");
        ui.beginRow(3, 26.f);
        if (ui.button("Burst"))
            pt.emitBurst(24);
        if (ui.button("Restart"))
            pt.restart();
        if (ui.button("Prewarm")) {
            WorldTransform wt = scene.worldTransform(e, false);
            pt.prewarm(1.5, wt.position);
        }
        ui.endRow();

        ui.dragFloat("pt_rate", "Rate (/s)", pt.rate, 1.f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Rate");

        ui.colorPicker("pt_cs", "Color Start", pt.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Color");

        ui.colorPicker("pt_ce", "Color End", pt.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle End Color");

        if (ui.button("Tune in Effects Window")) {
            state.dock.showBottom = true;
            state.bottomTab = 1;
            state.effectsSubTab = 2;
        }
        if (ui.button("Remove Particles")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ParticleEmitterComponent>();
            commitDiscrete("Remove Particles", before);
        }
    }

    // --- Ribbon Trail (Milestone 3!) ---
    if (auto *trPtr = e.tryGet<TrailComponent>();
        trPtr && ui.collapsingHeader("ch_tr_fx", "Ribbon Trail", openTrail_)) {
        auto &tr = *trPtr;
        checkboxWithUndo("Emitting", tr.emitting, "Toggle Trail");
        ui.dragFloat("tr_life", "Lifetime (s)", tr.lifetime, 0.05f, 0.05f, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Lifetime");

        ui.dragFloat("tr_ws", "Width Start", tr.widthStart, 0.02f, 0.01f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Width");

        ui.dragFloat("tr_we", "Width End", tr.widthEnd, 0.02f, 0.0f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail End Width");

        ui.colorPicker("tr_cs", "Color Start", tr.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Color");

        ui.colorPicker("tr_ce", "Color End", tr.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail End Color");

        ui.dragFloat("tr_em", "HDR Emission", tr.emission, 0.1f, 0.f, 25.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Emission");

        ui.beginRow(2, 26.f);
        if (ui.button("Clear Ribbon"))
            tr.clear();
        if (ui.button("Effects Window")) {
            state.dock.showBottom = true;
            state.bottomTab = 1;
            state.effectsSubTab = 2;
        }
        ui.endRow();

        if (ui.button("Remove Trail")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<TrailComponent>();
            commitDiscrete("Remove Trail", before);
        }
    }

    // --- Terrain Component (Milestone 4!) ---
    if (auto *tcPtr = e.tryGet<TerrainComponent>();
        tcPtr && tcPtr->asset && ui.collapsingHeader("ch_terr", "Terrain Heightfield", openTerrain_)) {
        auto &tc = *tcPtr;
        const auto &ta = *tc.asset;
        ui.valueRow("Grid", std::to_string(ta.width) + " x " + std::to_string(ta.height),
                    ui.theme().accent);
        ui.valueRow("World Size",
                    std::to_string(int(ta.worldWidth())) + "m x " +
                        std::to_string(int(ta.worldDepth())) + "m",
                    ui.theme().muted);
        checkboxWithUndo("Visible", tc.visible, "Toggle Terrain Visible");
        checkboxWithUndo("Casts Shadow", tc.castsShadow, "Toggle Terrain Shadow");
        if (ui.button("Open Terrain Sculptor", 0.f, true)) {
            state.dock.showBottom = true;
            state.bottomTab = 2;
        }
        if (ui.button("Remove Terrain")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<TerrainComponent>();
            commitDiscrete("Remove Terrain", before);
        }
    }

    // --- Audio Source (Milestone 2!) ---
    if (auto *asPtr = e.tryGet<AudioSourceComponent>();
        asPtr && ui.collapsingHeader("ch_aud", "Audio Source", openAudio_)) {
        auto &as = *asPtr;
        UiRect clipSlot = ui.allocateRect(0.f, 24.f);
        ui.canvas().roundedRect(clipSlot.x, clipSlot.y, clipSlot.w, clipSlot.h,
                                ui.theme().controlBg, 0.9f, 3.f, 1.f, ui.theme().border, 0.3f);
        std::string cName =
            !as.clipPath.empty() ? shortFileName(as.clipPath) : "Drop .wav/.mp3/.ogg here";
        ui.canvas().textAligned(clipSlot.x + 6.f, clipSlot.y, clipSlot.w - 12.f, clipSlot.h,
                                "Clip: " + cName, uiTextScale(ui.theme(), 1.05f),
                                !as.clipPath.empty() ? ui.theme().accent : ui.theme().muted,
                                TextAlign::Start,
                                TextAlign::Center, 0.95f, ui.theme().font);
        if (ws && assets) {
            if (auto dropped = ui.acceptDragDrop(clipSlot, "asset:audio")) {
                AssetActions::assignAudioToEntity(scene, undo, state, *ws, *assets, e.id(),
                                                  dropped->data);
            }
        }
        if (!as.clipPath.empty() && ui.button("Preview Audio Clip"))
            act.requestPreviewAudioPath = as.clipPath;

        static constexpr std::array<std::string_view, 5> kBuses{"Master", "Sfx", "Music", "Ambient",
                                                                "Ui"};
        int busIdx = int(as.bus);
        if (ui.dropdown("as_bus", "Bus", busIdx, kBuses)) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            as.bus = AudioBus(busIdx);
            commitDiscrete("Change Audio Bus", before);
        }
        ui.slider("Volume", as.volume, 0.f, 2.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Audio Volume");

        ui.slider("Pitch", as.pitch, 0.25f, 2.5f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Audio Pitch");

        checkboxWithUndo("Loop", as.loop, "Toggle Audio Loop");
        checkboxWithUndo("Play on Start", as.playOnStart, "Toggle PlayOnStart");
        checkboxWithUndo("Spatial 3D", as.spatial, "Toggle Spatial Audio");
        if (as.spatial) {
            ui.dragFloat("as_mind", "Min Distance", as.minDistance, 0.2f, 0.2f, 100.f, "%.1f");
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Audio MinDist");
            ui.dragFloat("as_maxd", "Max Distance", as.maxDistance, 0.5f, as.minDistance + 0.5f,
                         500.f, "%.1f");
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Audio MaxDist");
        }
        if (ui.button("Remove Audio Source")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<AudioSourceComponent>();
            commitDiscrete("Remove Audio Source", before);
        }
    }

    // --- Script / Behavior (Milestone 5) ---
    if (auto *scPtr = e.tryGet<ScriptComponent>();
        scPtr && ui.collapsingHeader("ins_script", "Script / Behavior", openScript_)) {
        auto &sc = *scPtr;
        checkboxWithUndo("Enabled", sc.enabled, "Toggle Script Enabled");
        static constexpr std::array<std::string_view, 7> kBehPresets{
            "ScriptRules", "Spinner", "Floater", "ThirdPersonMover", "CharacterMover", "PatrolAgent",
            "Custom"};
        int presetIdx = 6;
        for (int i = 0; i < 6; ++i)
            if (sc.behaviorId == kBehPresets[std::size_t(i)])
                presetIdx = i;
        if (ui.dropdown("sc_beh", "Behavior", presetIdx, kBehPresets)) {
            if (presetIdx < 6) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.behaviorId = std::string(kBehPresets[std::size_t(presetIdx)]);
                commitDiscrete("Change Script Behavior", before);
            }
        }
        textInputWithUndo("sc_id", "Behavior ID", sc.behaviorId, 64, "ScriptRules",
                          "Edit Behavior ID");

        if (sc.behaviorId == "ScriptRules" || !sc.rules.empty()) {
            if (ui.button("+ Add Rule")) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                ScriptRule r;
                r.trigger = ScriptTrigger::OnUpdate;
                r.action = ScriptAction::Rotate;
                r.vecParam = {0.0, 1.0, 0.0};
                sc.rules.push_back(std::move(r));
                commitDiscrete("Add Script Rule", before);
            }
            static constexpr std::array<std::string_view, 6> kTriggers{
                "OnStart", "OnUpdate", "OnTimer", "OnTrigger", "OnCollision", "OnKey"};
            static constexpr std::array<std::string_view, 11> kActions{
                "Rotate",      "Translate",     "OscillateY", "SetVelocity",
                "ToggleLight", "SetVisible",    "EmitBurst",  "PlaySound",
                "DestroySelf", "LoadScene",     "QuitGame"};

            int removeIdx = -1;
            for (std::size_t ri = 0; ri < sc.rules.size(); ++ri) {
                auto &r = sc.rules[ri];
                std::string pfx = "sr_" + std::to_string(ri);
                ui.separator();
                int trigIdx = int(r.trigger);
                if (ui.dropdown(pfx + "_t", "Trigger #" + std::to_string(ri + 1), trigIdx,
                                kTriggers)) {
                    std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                    r.trigger = ScriptTrigger(trigIdx);
                    commitDiscrete("Change Rule Trigger", before);
                }
                int actIdx = int(r.action);
                if (ui.dropdown(pfx + "_a", "Action", actIdx, kActions)) {
                    std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                    r.action = ScriptAction(actIdx);
                    commitDiscrete("Change Rule Action", before);
                }
                if (r.trigger == ScriptTrigger::OnTimer) {
                    ui.dragFloat(pfx + "_iv", "Interval (s)", r.interval, 0.1f, 0.05f, 120.f,
                                 "%.2f");
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Interval");
                } else if (r.trigger == ScriptTrigger::OnKeyPressed) {
                    textInputWithUndo(pfx + "_k", "Key / Action", r.keyName, 32, "Space",
                                      "Edit Rule Key");
                }
                if (r.action == ScriptAction::Rotate || r.action == ScriptAction::Translate ||
                    r.action == ScriptAction::OscillateY || r.action == ScriptAction::SetVelocity) {
                    ui.vec3Field(pfx + "_v", "Vec Param", r.vecParam, 0.1f);
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Vec3");
                }
                if (r.action == ScriptAction::OscillateY || r.action == ScriptAction::ToggleLight ||
                    r.action == ScriptAction::SetVisible || r.action == ScriptAction::EmitParticles) {
                    ui.dragFloat(pfx + "_f", "Value", r.floatParam, 0.1f, 0.f, 100.f, "%.2f");
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Value");
                }
                if (r.action == ScriptAction::LoadScene) {
                    textInputWithUndo(pfx + "_s", "Target Scene", r.stringParam, 64, "Main",
                                      "Edit Target Scene");
                }
                if (ui.button("Delete Rule #" + std::to_string(ri + 1)))
                    removeIdx = int(ri);
            }
            if (removeIdx >= 0 && std::size_t(removeIdx) < sc.rules.size()) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.rules.erase(sc.rules.begin() + removeIdx);
                commitDiscrete("Delete Script Rule", before);
            }
        }

        ui.beginRow(2, 26.f);
        if (ws && ws->isOpen() && ui.button("+ New C++ Behavior")) {
            std::string clsName;
            for (char ch : sc.behaviorId) {
                if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')
                    clsName.push_back(ch);
            }
            if (clsName.empty() || clsName == "ScriptRules")
                clsName = "CustomBehavior";
            auto scriptsDir = AssetPaths::utf8ToPath(ws->rootDir()) / "Scripts";
            std::error_code ec;
            std::filesystem::create_directories(scriptsDir, ec);
            auto hdr = scriptsDir / (clsName + ".hpp");
            if (!std::filesystem::exists(hdr, ec)) {
                std::ofstream out(hdr, std::ios::binary);
                out << "#pragma once\n"
                    << "#include \"scene/BehaviorRegistry.hpp\"\n"
                    << "#include \"scene/Entity.hpp\"\n\n"
                    << "class " << clsName << " final : public sos::Behavior {\n"
                    << "    float speed_ = 1.0f;\n"
                    << "  public:\n"
                    << "    explicit " << clsName << "(const sos::BehaviorRegistry::PropertyMap &p) {\n"
                    << "        speed_ = sos::PropertyBag{&p}.getFloat(\"speed\", 1.0f);\n"
                    << "    }\n"
                    << "    void onUpdate(double dt) override {\n"
                    << "        entity().transform().rotation.y += speed_ * float(dt);\n"
                    << "    }\n"
                    << "};\n"
                    << "SOS_REGISTER_BEHAVIOR(\"" << clsName << "\", " << clsName << ");\n";
            }
            state.toasts.push("Created Scripts/" + clsName + ".hpp", 2.5f, {0.22, 0.86, 0.62});
        }
        if (ui.button("Remove Script")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ScriptComponent>();
            commitDiscrete("Remove Script", before);
        }
        ui.endRow();
    }

    ui.separator();

    static constexpr std::array<std::string_view, 11> kAddComps{
        "+ Add Component...", "Mesh (Cube)",     "Point Light",      "Collider (Box)",
        "RigidBody",          "Reflection Probe", "Particle Emitter", "Ribbon Trail",
        "Blank Terrain",      "Audio Source",     "Script / Behavior"};
    int addChoice = 0;
    if (ui.dropdown("ins_add", {}, addChoice, kAddComps) && addChoice > 0) {
        std::string before = SceneSerializer::serializeEntity(e, assetRoot);
        if (addChoice == 1 && !e.has<MeshComponent>()) {
            MeshComponent mc;
            assignPrimitive(mc, 0);
            mc.material = std::make_shared<MaterialAsset>();
            e.emplace<MeshComponent>(std::move(mc));
        } else if (addChoice == 2 && !e.has<PointLightComponent>()) {
            e.emplace<PointLightComponent>();
        } else if (addChoice == 3 && !e.has<ColliderComponent>()) {
            e.emplace<ColliderComponent>();
        } else if (addChoice == 4 && !e.has<RigidBodyComponent>()) {
            e.emplace<RigidBodyComponent>();
        } else if (addChoice == 5 && !e.has<ReflectionProbeComponent>()) {
            e.emplace<ReflectionProbeComponent>();
        } else if (addChoice == 6 && !e.has<ParticleEmitterComponent>()) {
            e.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
        } else if (addChoice == 7 && !e.has<TrailComponent>()) {
            e.emplace<TrailComponent>();
        } else if (addChoice == 8 && !e.has<TerrainComponent>()) {
            TerrainComponent tc;
            tc.asset = TerrainAsset::createFlat(128, 1.0f);
            tc.terrainPath = "Assets/Terrain_" + std::to_string(e.id()) + ".sosterrain";
            tc.asset->sourcePath = tc.terrainPath;
            e.emplace<TerrainComponent>(std::move(tc));
        } else if (addChoice == 9 && !e.has<AudioSourceComponent>()) {
            e.emplace<AudioSourceComponent>();
        } else if (addChoice == 10 && !e.has<ScriptComponent>()) {
            ScriptComponent sc;
            sc.behaviorId = "ScriptRules";
            ScriptRule r;
            r.trigger = ScriptTrigger::OnUpdate;
            r.action = ScriptAction::Rotate;
            r.vecParam = {0.0, 1.0, 0.0};
            sc.rules.push_back(std::move(r));
            e.emplace<ScriptComponent>(std::move(sc));
        }
        commitDiscrete("Add Component", before);
    }
}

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

    if (ui.collapsingHeader("ch_lit", "Scene Lighting & Post", openLighting_)) {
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
        ui.slider("Exposure", l.post.exposure, 0.2f, 3.f, "%.2f");
        if (ui.lastItemEditStarted()) beginSceneEdit();
        if (ui.lastItemEditFinished()) finishSceneEdit("Edit Exposure");

        static constexpr std::array<std::string_view, 3> kTM{"Clamp", "Neutral PBR", "ACES"};
        int tmIdx = int(l.post.toneMap);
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

void EditorPanels::drawAssetsTab(UiContext &ui, Scene &scene, EditorState &state, UiRect bounds,
                                 EditorPanelActions &act, ProjectWorkspace *ws,
                                 AssetDatabase *assetDb) {
    if (!ws || !assetDb || !ws->isOpen()) {
        ui.canvas().textAligned(bounds.x + 16.f, bounds.y, bounds.w - 32.f, bounds.h,
                                "No project workspace open. Use File -> New Project or Open Project.",
                                1.25f, ui.theme().muted, TextAlign::Center, TextAlign::Center, 0.9f,
                                ui.theme().font);
        return;
    }

    constexpr float kBarH = 30.f;
    const float folderW = std::clamp(bounds.w * 0.18f, 165.f, 230.f);
    auto &c = ui.canvas();
    const auto &th = ui.theme();

    // Top Asset toolbar (folder path, search, type filter, actions)
    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    if (ui.buttonAt("as_imp", {bx, by, 72.f, bh}, "+ Import"))
        act.requestImportAsset = true;
    bx += 76.f;
    if (ui.buttonAt("as_newm", {bx, by, 78.f, bh}, "+ Material")) {
        std::string rel = AssetActions::createMaterialAsset(*ws, "NewMaterial", 0);
        if (!rel.empty()) {
            assetDb->refresh();
            state.selectedAssetPath = rel;
            state.toasts.push("Created " + rel);
            state.log("Created material asset: " + rel, EditorState::LogEntry::Level::Success);
        }
    }
    bx += 82.f;
    if (ui.buttonAt("as_ref", {bx, by, 66.f, bh}, "Refresh"))
        act.requestRefreshAssets = true;
    bx += 74.f;

    // Filter chips
    static constexpr std::array<std::string_view, 7> kFChips{"All", "3D",  "Tex", "Mat",
                                                             "Wav", "Scn", "Pfb"};
    for (int i = 0; i < int(kFChips.size()); ++i) {
        float cw = i == 0 ? 34.f : 38.f;
        if (ui.buttonAt("af_" + std::to_string(i), {bx, by, cw, bh}, kFChips[std::size_t(i)],
                        state.assetFilterTab == i))
            state.assetFilterTab = i;
        bx += cw + 3.f;
    }

    // Inline Search Box on the right of the toolbar
    float searchW = std::min(220.f, std::max(90.f, bounds.x + bounds.w - bx - 14.f));
    if (searchW >= 90.f) {
        if (ui.beginPanel("as_srch_p", bounds.x + bounds.w - searchW - 8.f, bounds.y - 2.f, searchW,
                          kBarH + 4.f, {}, 0.f, nullptr, UiPanelMode::FramelessPassive)) {
            ui.textInput("as_search", {}, state.assetSearch, 48, "Search assets...");
            ui.endPanel();
        }
    }

    UiRect leftPane{bounds.x, bounds.y + kBarH, folderW, std::max(1.f, bounds.h - kBarH)};
    UiRect rightPane{bounds.x + folderW + 1.f, bounds.y + kBarH,
                     std::max(1.f, bounds.w - folderW - 1.f), std::max(1.f, bounds.h - kBarH)};

    // Left folder tree
    if (ui.beginPanel("as_folders", leftPane.x, leftPane.y, leftPane.w, leftPane.h, {}, 0.f,
                      &state.assetsFolderScroll, UiPanelMode::Interactive)) {
        for (const auto &f : assetDb->folders()) {
            int depth = 0;
            for (char ch : f)
                if (ch == '/')
                    ++depth;
            std::string lbl = f.empty() ? ws->manifest().name : shortFileName(f);
            bool dummyOpen = true;
            ui.pushId("fld_" + f);
            auto res = ui.treeNode("f", lbl, depth, false, dummyOpen, state.activeAssetFolder == f);
            ui.popId();
            if (res.clicked)
                state.activeAssetFolder = f;
        }
        ui.endPanel();
    }

    // Right asset tile grid
    constexpr float kFooterH = 26.f;
    const bool hasSel = !state.selectedAssetPath.empty();
    UiRect gridPane{rightPane.x, rightPane.y, rightPane.w,
                    std::max(1.f, rightPane.h - (hasSel ? kFooterH : 0.f))};

    static constexpr int kKindMap[7] = {-1,
                                        int(AssetKind::Model),
                                        int(AssetKind::Texture),
                                        int(AssetKind::Material),
                                        int(AssetKind::Audio),
                                        int(AssetKind::Scene),
                                        int(AssetKind::Prefab)};
    int kindFilter = kKindMap[std::clamp(state.assetFilterTab, 0, 6)];
    auto items = assetDb->query(state.activeAssetFolder, state.assetSearch, kindFilter);

    if (ui.beginPanel("as_grid_p", gridPane.x, gridPane.y, gridPane.w, gridPane.h, {}, 0.f,
                      &state.assetsGridScroll, UiPanelMode::Interactive)) {
        if (items.empty()) {
            ui.label("Empty folder. Drop files into project folder or click + Import.", 1.2f, true);
        } else {
            const float availW = std::max(100.f, gridPane.w - 30.f);
            const int cols = std::max(1, int(availW / 102.f));
            if (ui.beginGrid("as_grid", cols, 92.f, 8.f)) {
                for (const AssetEntry *entry : items) {
                    UiRect card = ui.allocateRect(92.f, 88.f);
                    ui.pushId("at_" + entry->relPath);
                    auto st = ui.interact("tile", card, false);
                    if (entry->kind != AssetKind::Folder) {
                        ui.beginDragSource("drag", card,
                                           {AssetDatabase::dragPayloadType(entry->kind),
                                            entry->relPath, entry->name});
                    }
                    ui.popId();

                    bool selected = (state.selectedAssetPath == entry->relPath);
                    Vec3 badgeCol = assetKindColor(entry->kind);
                    c.roundedRect(card.x, card.y, card.w, card.h,
                                  selected ? th.controlActive
                                           : (st.hovered ? th.controlHover : th.controlBg),
                                  0.92f, 5.f, selected ? 1.5f : 1.f,
                                  selected ? th.accent : badgeCol, selected ? 0.9f : 0.45f);

                    TextureImagePtr thumb = assetDb->thumbnailFor(*entry, *ws);
                    if (thumb && thumb->valid()) {
                        c.image(card.x + (card.w - 52.f) * 0.5f, card.y + 6.f, 52.f, 52.f, thumb,
                                {1, 1, 1}, 1.f, 4.f);
                    } else {
                        UiRect badgeR{card.x + (card.w - 52.f) * 0.5f, card.y + 10.f, 52.f, 40.f};
                        c.roundedRect(badgeR.x, badgeR.y, badgeR.w, badgeR.h, badgeCol, 0.25f, 6.f,
                                      1.2f, badgeCol, 0.78f);
                        c.textAligned(badgeR.x, badgeR.y, badgeR.w, badgeR.h,
                                      AssetDatabase::kindBadge(entry->kind), 1.35f, badgeCol,
                                      TextAlign::Center, TextAlign::Center, 1.f, th.font);
                    }

                    c.pushClip(card.x + 3.f, card.y + 62.f, card.w - 6.f, 24.f);
                    c.textAligned(card.x + 4.f, card.y + 62.f, card.w - 8.f, 22.f, entry->name,
                                  1.0f, th.text, TextAlign::Center, TextAlign::Center, 0.95f,
                                  th.font);
                    c.popClip();

                    if (st.clicked) {
                        state.selectedAssetPath = entry->relPath;
                        if (ui.input().mouseDoubleClick) {
                            if (entry->kind == AssetKind::Folder) {
                                state.activeAssetFolder = entry->relPath;
                            } else if (entry->kind == AssetKind::Model) {
                                act.requestSpawnModelPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Prefab) {
                                act.requestInstantiatePrefabPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Scene) {
                                act.requestOpenScenePath = entry->relPath;
                            } else if (entry->kind == AssetKind::Material) {
                                act.requestApplyMaterialPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Audio) {
                                act.requestPreviewAudioPath = entry->relPath;
                            } else if (entry->kind == AssetKind::UiDoc) {
                                act.requestOpenUiDocPath = entry->relPath;
                            }
                        }
                    }
                }
                ui.endGrid();
            }
        }
        ui.endPanel();
    }

    // Selected asset action footer
    if (hasSel) {
        UiRect foot{rightPane.x, gridPane.y + gridPane.h, rightPane.w, kFooterH};
        c.rect(foot.x, foot.y, foot.w, foot.h, th.headerBg, 0.95f);
        c.textAligned(foot.x + 8.f, foot.y, foot.w - 220.f, foot.h, state.selectedAssetPath, 1.05f,
                      th.muted, TextAlign::Start, TextAlign::Center, 0.95f, th.font);
        AssetKind selKind = AssetDatabase::classifyPath(state.selectedAssetPath, false);
        float ax = foot.x + foot.w - 104.f;
        if (selKind == AssetKind::Model) {
            if (ui.buttonAt("as_spw", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Spawn 3D", true))
                act.requestSpawnModelPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Prefab) {
            if (ui.buttonAt("as_pfb", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Instantiate", true))
                act.requestInstantiatePrefabPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Scene) {
            if (ui.buttonAt("as_opn", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Open Scene", true))
                act.requestOpenScenePath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Material && state.selectedId != 0 &&
                   scene.find(state.selectedId) &&
                   scene.find(state.selectedId).has<MeshComponent>()) {
            if (ui.buttonAt("as_mat", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Apply Mat", true))
                act.requestApplyMaterialPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Audio) {
            if (ui.buttonAt("as_aud", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Play WAV", true))
                act.requestPreviewAudioPath = state.selectedAssetPath;
            if (ui.buttonAt("as_ast", {ax - 74.f, foot.y + 2.f, 68.f, kFooterH - 4.f}, "Stop"))
                act.requestStopAudioPreview = true;
        }
    }
}

void EditorPanels::drawEffectsTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                  UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets) {
    constexpr float kBarH = 30.f;
    auto &c = ui.canvas();
    const auto &th = ui.theme();

    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    struct SubDef {
        const char *id;
        const char *label;
        float w;
    };
    static constexpr SubDef kSubs[4] = {
        {"fx_sub_0", "Atmosphere & Sky", 142.f},
        {"fx_sub_1", "Post-FX & Grading", 148.f},
        {"fx_sub_2", "Particles & Trails", 148.f},
        {"fx_sub_3", "Audio Mixer & Reverb", 162.f},
    };
    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    for (int i = 0; i < 4; ++i) {
        if (ui.buttonAt(kSubs[i].id, {bx, by, kSubs[i].w, bh}, kSubs[i].label,
                        state.effectsSubTab == i)) {
            state.effectsSubTab = i;
            state.effectsScroll = 0.f;
        }
        bx += kSubs[i].w + 6.f;
    }

    UiRect body{bounds.x, bounds.y + kBarH, bounds.w, std::max(1.f, bounds.h - kBarH)};
    if (!ui.beginPanel("p_effects_body", body.x, body.y, body.w, body.h, {}, 0.f,
                       &state.effectsScroll, UiPanelMode::Interactive))
        return;

    if (state.effectsSubTab == 0)
        drawEffectsAtmosphere(ui, scene, state, undo);
    else if (state.effectsSubTab == 1)
        drawEffectsPostFx(ui, scene, state, undo);
    else if (state.effectsSubTab == 2)
        drawEffectsParticlesTrails(ui, scene, state, undo, ws, assets);
    else
        drawEffectsAudioDeck(ui, scene, state, undo);

    ui.endPanel();
}

void EditorPanels::drawEffectsAtmosphere(UiContext &ui, Scene &scene, EditorState &state,
                                         UndoStack &undo) {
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
        scene.invalidateReflectionProbes();
        if (recordUndo && editingScene_) {
            undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                std::move(lbl), editBeforeLight_, editBeforeRig_, editBeforeCamTarget_,
                scene.lighting, scene.rig, scene.cameraTarget));
            editingScene_ = false;
        }
    };

    auto &l = scene.lighting;
    ui.sectionHeader("24-HOUR TIME OF DAY & PROCEDURAL SKY");

    int hh = int(std::floor(state.timeOfDayHour)) % 24;
    if (hh < 0) hh += 24;
    int mm = int(std::floor((state.timeOfDayHour - std::floor(state.timeOfDayHour)) * 60.0f));
    char clockBuf[32]{};
    std::snprintf(clockBuf, sizeof(clockBuf), "%02d:%02d", hh, std::clamp(mm, 0, 59));

    ui.beginRow(5, 28.f);
    auto applyPresetHour = [&](const char *lbl, float hr, bool stars) {
        if (ui.button(lbl)) {
            beginSceneEdit();
            state.timeOfDayHour = hr;
            l.nightStars = stars;
            TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
            finishSceneEdit(std::string("TimeOfDay ") + lbl);
        }
    };
    applyPresetHour("Dawn (06:00)", 6.0f, false);
    applyPresetHour("Noon (12:30)", 12.5f, false);
    applyPresetHour("Sunset (18:15)", 18.25f, false);
    applyPresetHour("Midnight (00:00)", 0.0f, true);
    if (ui.button("Rebake Probes", 0.f, true)) {
        scene.invalidateReflectionProbes();
        state.toasts.push("Reflection probes queued for rebake", 2.f);
    }
    ui.endRow();

    ui.beginRow(2, 36.f);
    if (ui.slider(std::string("Time of Day (") + clockBuf + ")", state.timeOfDayHour, 0.f, 23.98f,
                  "%.2f h")) {
        TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
        scene.invalidateReflectionProbes();
    }
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool todFin = ui.lastItemEditFinished();

    if (ui.slider("Sun Azimuth Tilt", state.timeOfDayAzimuth, -1.5f, 1.5f, "%.2f rad")) {
        TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
        scene.invalidateReflectionProbes();
    }
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool azFin = ui.lastItemEditFinished();
    ui.endRow();
    if (todFin || azFin) finishSceneEdit("Edit Time of Day");

    ui.beginRow(3, 36.f);
    ui.slider("Sun Intensity", l.sunIntensity, 0.f, 3.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool siFin = ui.lastItemEditFinished();

    ui.slider("Cloud Coverage", l.cloudCoverage, 0.f, 1.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool ccFin = ui.lastItemEditFinished();

    ui.slider("Cloud Speed", l.cloudSpeed, 0.f, 0.2f, "%.3f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool csFin = ui.lastItemEditFinished();
    ui.endRow();
    if (siFin || ccFin || csFin) finishSceneEdit("Edit Sky & Clouds");

    ui.beginRow(3, 28.f);
    ui.colorPicker("fx_sun_col", "Sun Color", l.sunColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool scFin = ui.lastItemEditFinished();

    ui.colorPicker("fx_hor_col", "Horizon", l.horizonColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hcFin = ui.lastItemEditFinished();

    ui.colorPicker("fx_zen_col", "Zenith", l.zenithColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool zcFin = ui.lastItemEditFinished();
    ui.endRow();
    if (scFin || hcFin || zcFin) finishSceneEdit("Edit Sky Colors");

    ui.beginRow(3, 28.f);
    {
        SceneLighting before = l;
        if (ui.checkbox("Night Stars & Moon", l.nightStars)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Night Stars", before, scene.rig, scene.cameraTarget, l, scene.rig,
                    scene.cameraTarget));
            }
            scene.invalidateReflectionProbes();
        }
    }
    {
        SceneLighting before = l;
        if (ui.checkbox("Dynamic Shadows", l.shadows)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Shadows", before, scene.rig, scene.cameraTarget, l, scene.rig,
                    scene.cameraTarget));
            }
        }
    }
    {
        static constexpr std::array<std::string_view, 3> kRes{"512", "1024", "2048"};
        int rIdx = l.shadowResolution >= 2048 ? 2 : (l.shadowResolution >= 1024 ? 1 : 0);
        if (ui.dropdown("fx_shres", "Shadow Map", rIdx, kRes)) {
            beginSceneEdit();
            l.shadowResolution = rIdx == 2 ? 2048u : (rIdx == 1 ? 1024u : 512u);
            finishSceneEdit("Change Shadow Resolution");
        }
    }
    ui.endRow();

    ui.separator();
    ui.sectionHeader("EXPONENTIAL HEIGHT FOG & SHADOW CASCADES");

    ui.beginRow(3, 36.f);
    ui.slider("Height Fog Density", l.heightFogDensity, 0.f, 0.25f, "%.3f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfdFin = ui.lastItemEditFinished();

    ui.slider("Fog Base Y", l.heightFogBase, -20.f, 60.f, "%.1f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfbFin = ui.lastItemEditFinished();

    ui.slider("Fog Falloff", l.heightFogFalloff, 0.01f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hffFin = ui.lastItemEditFinished();
    ui.endRow();
    if (hfdFin || hfbFin || hffFin) finishSceneEdit("Edit Height Fog");

    ui.beginRow(3, 36.f);
    ui.colorPicker("fx_fog_col", "Fog Color", l.heightFogColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfcFin = ui.lastItemEditFinished();

    ui.slider("Sun Inscatter", l.heightFogSunInscatter, 0.f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfiFin = ui.lastItemEditFinished();

    ui.slider("Env Reflections", l.environmentReflections, 0.f, 2.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool erFin = ui.lastItemEditFinished();
    ui.endRow();
    if (hfcFin || hfiFin || erFin) finishSceneEdit("Edit Fog & Reflections");

    ui.beginRow(3, 36.f);
    {
        static constexpr std::array<std::string_view, 2> kCasc{"1 Cascade", "2 Cascades (CSM)"};
        int cIdx = l.shadowCascades >= 2 ? 1 : 0;
        if (ui.dropdown("fx_casc", "Cascades", cIdx, kCasc)) {
            beginSceneEdit();
            l.shadowCascades = cIdx + 1;
            finishSceneEdit("Change Shadow Cascades");
        }
    }
    ui.slider("Shadow Range", l.shadowRange, 10.f, 160.f, "%.0f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool srFin = ui.lastItemEditFinished();

    ui.slider("Distance Fog Scale", l.fogDistanceScale, 0.1f, 4.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool dfsFin = ui.lastItemEditFinished();
    ui.endRow();
    if (srFin || dfsFin) finishSceneEdit("Edit Shadow & Fog Range");
}

void EditorPanels::drawEffectsPostFx(UiContext &ui, Scene &scene, EditorState &state,
                                     UndoStack &undo) {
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

    auto &p = scene.lighting.post;
    ui.sectionHeader("1-CLICK FILAMENT LOOK PRESETS");
    ui.beginRow(3, 28.f);
    if (ui.button("Neutral Studio")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 0);
        state.activeLookPreset = 0;
        finishSceneEdit("Look Preset: Neutral Studio");
    }
    if (ui.button("Fall Guys (Stylized)")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 1);
        state.activeLookPreset = 1;
        finishSceneEdit("Look Preset: Stylized");
    }
    if (ui.button("Realistic (Cinema)")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 2);
        state.activeLookPreset = 2;
        finishSceneEdit("Look Preset: Realistic Cinema");
    }
    ui.endRow();

    ui.sectionHeader("POST-PROCESSING & COLOR GRADING");

    ui.beginRow(4, 28.f);
    if (ui.button("Neutral PBR")) {
        beginSceneEdit();
        p = PostSettings{};
        finishSceneEdit("PostFX Neutral");
    }
    if (ui.button("Cinematic ACES")) {
        beginSceneEdit();
        p.toneMap = ToneMap::Aces;
        p.exposure = 1.08f;
        p.bloom = true;
        p.bloomThreshold = 1.10f;
        p.bloomIntensity = 0.28f;
        p.ambientOcclusion = true;
        p.aoRadius = 0.85f;
        p.aoIntensity = 0.55f;
        p.saturation = 1.08f;
        p.colorGain = {1.03, 1.00, 0.96};
        p.colorLift = {0.0, 0.0, 0.01};
        finishSceneEdit("PostFX Cinematic");
    }
    if (ui.button("Vivid Stylized")) {
        beginSceneEdit();
        p.toneMap = ToneMap::AgX;
        p.exposure = 1.12f;
        p.bloom = true;
        p.bloomThreshold = 1.0f;
        p.bloomIntensity = 0.34f;
        p.saturation = 1.28f;
        p.colorGain = {1.04, 1.02, 1.0};
        p.colorLift = {0.01, 0.01, 0.0};
        finishSceneEdit("PostFX Vivid");
    }
    if (ui.button("Moody Noir")) {
        beginSceneEdit();
        p.toneMap = ToneMap::Aces;
        p.exposure = 0.86f;
        p.bloom = true;
        p.bloomThreshold = 1.25f;
        p.bloomIntensity = 0.20f;
        p.ambientOcclusion = true;
        p.aoRadius = 1.10f;
        p.aoIntensity = 0.78f;
        p.saturation = 0.38f;
        p.colorGain = {0.92, 0.96, 1.06};
        p.colorLift = {-0.02, -0.01, 0.02};
        finishSceneEdit("PostFX Moody Noir");
    }
    ui.endRow();

    ui.beginRow(3, 36.f);
    {
        static constexpr std::array<std::string_view, 4> kTM{"Clamp (None)", "Neutral PBR", "ACES",
                                                            "AgX (Filmic)"};
        int tmIdx = int(p.toneMap);
        if (ui.dropdown("fx_tm", "Tone Map", tmIdx, kTM)) {
            beginSceneEdit();
            p.toneMap = ToneMap(tmIdx);
            finishSceneEdit("Change Tone Map");
        }
    }
    ui.slider("Exposure", p.exposure, 0.2f, 3.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool expFin = ui.lastItemEditFinished();

    ui.slider("Saturation", p.saturation, 0.f, 2.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool satFin = ui.lastItemEditFinished();
    ui.endRow();
    if (expFin || satFin) finishSceneEdit("Edit Exposure/Saturation");

    ui.beginRow(3, 36.f);
    {
        SceneLighting before = scene.lighting;
        if (ui.checkbox("Enable Bloom", p.bloom)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Bloom", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.slider("Bloom Threshold", p.bloomThreshold, 0.3f, 3.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool btFin = ui.lastItemEditFinished();

    ui.slider("Bloom Intensity", p.bloomIntensity, 0.f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool biFin = ui.lastItemEditFinished();
    ui.endRow();
    if (btFin || biFin) finishSceneEdit("Edit Bloom");

    ui.beginRow(3, 36.f);
    {
        SceneLighting before = scene.lighting;
        if (ui.checkbox("Enable SSAO", p.ambientOcclusion)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle SSAO", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.slider("AO Radius", p.aoRadius, 0.1f, 3.0f, "%.2f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool aorFin = ui.lastItemEditFinished();

    ui.slider("AO Intensity", p.aoIntensity, 0.f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool aoiFin = ui.lastItemEditFinished();
    ui.endRow();
    if (aorFin || aoiFin) finishSceneEdit("Edit SSAO");

    ui.beginRow(2, 28.f);
    ui.colorPicker("fx_gain", "Color Gain (Highlights)", p.colorGain);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool gFin = ui.lastItemEditFinished();

    ui.vec3Field("fx_lift", "Color Lift (Shadows)", p.colorLift, 0.01f, 0.f);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool lfFin = ui.lastItemEditFinished();
    ui.endRow();
    if (gFin || lfFin) finishSceneEdit("Edit Color Grading");

    ui.beginRow(4, 36.f);
    ui.slider("Contrast", p.contrast, 0.5f, 1.6f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool cFin = ui.lastItemEditFinished();
    ui.slider("Vibrance", p.vibrance, 0.0f, 2.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool vFin = ui.lastItemEditFinished();
    ui.slider("Temperature", p.temperature, -1.0f, 1.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool tFin = ui.lastItemEditFinished();
    ui.slider("Tint", p.tint, -1.0f, 1.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool tiFin = ui.lastItemEditFinished();
    ui.endRow();
    if (cFin || vFin || tFin || tiFin) finishSceneEdit("Edit Filament Grading");

    ui.beginRow(4, 28.f);
    {
        bool ssr = p.ssrEnabled;
        bool vig = p.vignetteEnabled;
        bool taa = p.taaEnabled;
        bool dof = p.dofEnabled;
        bool cSsr = ui.checkbox("SSR", ssr);
        bool cVig = ui.checkbox("Vignette", vig);
        bool cTaa = ui.checkbox("TAA", taa);
        bool cDof = ui.checkbox("DoF", dof);
        if (cSsr || cVig || cTaa || cDof) {
            SceneLighting before = scene.lighting;
            p.ssrEnabled = ssr;
            p.vignetteEnabled = vig;
            p.taaEnabled = taa;
            p.dofEnabled = dof;
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Filament PostFX", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.endRow();
}

void EditorPanels::drawEffectsParticlesTrails(UiContext &ui, Scene &scene, EditorState &state,
                                              UndoStack &undo, const ProjectWorkspace *ws,
                                              AssetCache *assets) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    const std::string_view assetRoot = ws ? std::string_view(ws->rootDir()) : std::string_view{};

    ui.beginRow(4, 28.f);
    ui.checkbox("Live Edit VFX Preview", state.previewEffectsInEdit);
    ui.checkbox("Preview Trail Orbit", state.previewTrailOrbit);
    if (ui.button("+ Particle Entity"))
        createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter, 0, opt);
    if (ui.button("+ Trail Entity"))
        createEntity(scene, undo, state, CreateEntityKind::Trail, 0, opt);
    ui.endRow();

    Entity sel = state.selectedId ? scene.find(state.selectedId) : Entity{};
    if (!sel) {
        ui.separator();
        ui.label("Select an entity in Hierarchy/Viewport or spawn a Particle / Trail entity above.",
                 1.25f, true);
        return;
    }

    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != sel.id())) {
            editingEntity_ = true;
            editEntityId_ = sel.id();
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(sel, assetRoot);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == sel.id()) {
            std::string after = SceneSerializer::serializeEntity(sel, assetRoot);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), sel.id(), std::move(editBeforeEntityJson_), std::move(after),
                    opt));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(sel, assetRoot);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), sel.id(), before, std::move(after), opt));
        }
    };

    if (!sel.has<ParticleEmitterComponent>() && !sel.has<TrailComponent>()) {
        ui.separator();
        ui.label("Selected entity '" + sel.name() + "' has no Particle Emitter or Ribbon Trail.",
                 1.25f, true);
        ui.beginRow(2, 28.f);
        if (ui.button("+ Add Particle Emitter", 0.f, true)) {
            std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
            sel.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
            commitDiscrete("Add Particle Emitter", before);
        }
        if (ui.button("+ Add Ribbon Trail", 0.f, true)) {
            std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
            sel.emplace<TrailComponent>();
            commitDiscrete("Add Ribbon Trail", before);
        }
        ui.endRow();
        return;
    }

    if (auto *ptPtr = sel.tryGet<ParticleEmitterComponent>()) {
        auto &pt = *ptPtr;
        ui.separator();
        ui.sectionHeader("PARTICLE EMITTER  -  " + sel.name() + " (" +
                         std::to_string(pt.live.size()) + " live)");

        ui.beginRow(6, 26.f);
        auto presetBtn = [&](const char *lbl, ParticleEmitterComponent val) {
            if (ui.button(lbl)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt = std::move(val);
                commitDiscrete(std::string("Preset ") + lbl, before);
            }
        };
        presetBtn("Fire", ParticleEmitterComponent::fire());
        presetBtn("Smoke", ParticleEmitterComponent::smoke());
        presetBtn("Sparks", ParticleEmitterComponent::sparks());
        presetBtn("Fireflies", ParticleEmitterComponent::fireflies());
        presetBtn("Rain", ParticleEmitterComponent::rain());
        presetBtn("Magic Aura", ParticleEmitterComponent::magicAura());
        ui.endRow();

        ui.beginRow(4, 26.f);
        {
            bool val = pt.playing;
            if (ui.checkbox("Playing", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.playing = val;
                commitDiscrete("Toggle Particles", before);
            }
        }
        if (ui.button("Emit Burst (24)", 0.f, true))
            pt.emitBurst(24);
        if (ui.button("Restart"))
            pt.restart();
        if (ui.button("Prewarm 1.5s")) {
            WorldTransform wt = scene.worldTransform(sel, false);
            pt.prewarm(1.5, wt.position);
        }
        ui.endRow();

        ui.beginRow(3, 28.f);
        {
            static constexpr std::array<std::string_view, 4> kShp{"Point", "Sphere", "Box", "Cone"};
            int idx = int(pt.shape);
            if (ui.dropdown("fx_pt_shp", "Shape", idx, kShp)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.shape = EmitterShape(idx);
                commitDiscrete("Particle Shape", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 4> kSpr{"SoftGlow", "SmokePuff", "Spark",
                                                                  "Ring"};
            int idx = int(pt.sprite);
            if (ui.dropdown("fx_pt_spr", "Sprite", idx, kSpr)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.sprite = ParticleSprite(idx);
                commitDiscrete("Particle Sprite", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 2> kBld{"Alpha", "Additive"};
            int idx = int(pt.blend);
            if (ui.dropdown("fx_pt_bld", "Blend", idx, kBld)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.blend = BlendStyle(idx);
                commitDiscrete("Particle Blend", before);
            }
        }
        ui.endRow();

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_rate", "Rate (/s)", pt.rate, 1.f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r1 = ui.lastItemEditFinished();

        float maxP = float(pt.maxParticles);
        if (ui.dragFloat("fx_pt_max", "Max Count", maxP, 4.f, 1.f, 10000.f, "%.0f"))
            pt.maxParticles = std::uint32_t(std::clamp(std::lround(maxP), 1l, 10000l));
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r2 = ui.lastItemEditFinished();

        ui.slider("Spread", pt.spread, 0.f, 3.14f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r3 = ui.lastItemEditFinished();

        ui.slider("Drag", pt.drag, 0.f, 6.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r4 = ui.lastItemEditFinished();
        ui.endRow();
        if (r1 || r2 || r3 || r4) finishContinuous("Edit Particle Emission");

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_lmin", "Life Min", pt.lifetimeMin, 0.05f, 0.05f, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_lmax", "Life Max", pt.lifetimeMax, 0.05f, pt.lifetimeMin, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_smin", "Speed Min", pt.speedMin, 0.1f, 0.f, 60.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_smax", "Speed Max", pt.speedMax, 0.1f, pt.speedMin, 60.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l4 = ui.lastItemEditFinished();
        ui.endRow();
        if (l1 || l2 || l3 || l4) finishContinuous("Edit Particle Lifetime/Speed");

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_szs", "Size Start", pt.sizeStart, 0.02f, 0.01f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_sze", "Size End", pt.sizeEnd, 0.02f, 0.0f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_ems", "HDR Emis Start", pt.emissionStart, 0.1f, 0.f, 30.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_eme", "HDR Emis End", pt.emissionEnd, 0.1f, 0.f, 30.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s4 = ui.lastItemEditFinished();
        ui.endRow();
        if (s1 || s2 || s3 || s4) finishContinuous("Edit Particle Size/HDR");

        ui.beginRow(4, 28.f);
        ui.colorPicker("fx_pt_cs", "Color Start", pt.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool c1 = ui.lastItemEditFinished();

        ui.colorPicker("fx_pt_ce", "Color End", pt.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool c2 = ui.lastItemEditFinished();

        {
            bool val = pt.stretchWithVelocity;
            if (ui.checkbox("Velocity Stretch", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.stretchWithVelocity = val;
                commitDiscrete("Toggle Velocity Stretch", before);
            }
        }
        {
            bool val = pt.bounceFloor;
            if (ui.checkbox("Floor Bounce", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.bounceFloor = val;
                commitDiscrete("Toggle Floor Bounce", before);
            }
        }
        ui.endRow();
        if (c1 || c2) finishContinuous("Edit Particle Colors");

        ui.beginRow(2, 28.f);
        ui.vec3Field("fx_pt_grav", "Gravity", pt.gravity, 0.1f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool g1 = ui.lastItemEditFinished();

        float seedF = float(pt.seed & 0xFFFFull);
        if (ui.dragFloat("fx_pt_seed", "Deterministic Seed", seedF, 1.f, 1.f, 65535.f, "%.0f"))
            pt.setSeed(std::uint64_t(std::max(1l, std::lround(seedF))));
        if (ui.lastItemEditStarted()) beginContinuous();
        bool g2 = ui.lastItemEditFinished();
        ui.endRow();
        if (g1 || g2) finishContinuous("Edit Particle Physics");
    }

    if (auto *trPtr = sel.tryGet<TrailComponent>()) {
        auto &tr = *trPtr;
        ui.separator();
        ui.sectionHeader("3D RIBBON TRAIL  -  " + sel.name() + " (" +
                         std::to_string(tr.points.size()) + " pts)");

        ui.beginRow(4, 28.f);
        {
            bool val = tr.emitting;
            if (ui.checkbox("Emitting", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                tr.emitting = val;
                commitDiscrete("Toggle Trail Emitting", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 2> kBld{"Alpha", "Additive"};
            int idx = int(tr.blend);
            if (ui.dropdown("fx_tr_bld", "Blend", idx, kBld)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                tr.blend = BlendStyle(idx);
                commitDiscrete("Trail Blend", before);
            }
        }
        if (ui.button("Clear Ribbon"))
            tr.clear();
        if (ui.button(state.previewTrailOrbit ? "Stop Orbit Preview" : "Orbit Preview", 0.f,
                      state.previewTrailOrbit))
            state.previewTrailOrbit = !state.previewTrailOrbit;
        ui.endRow();

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_tr_life", "Lifetime (s)", tr.lifetime, 0.05f, 0.05f, 20.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_ws", "Width Start", tr.widthStart, 0.02f, 0.01f, 8.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_we", "Width End", tr.widthEnd, 0.02f, 0.0f, 8.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_em", "HDR Emission", tr.emission, 0.1f, 0.f, 25.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t4 = ui.lastItemEditFinished();
        ui.endRow();
        if (t1 || t2 || t3 || t4) finishContinuous("Edit Ribbon Trail");

        ui.beginRow(4, 28.f);
        ui.colorPicker("fx_tr_cs", "Color Start", tr.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc1 = ui.lastItemEditFinished();

        ui.colorPicker("fx_tr_ce", "Color End", tr.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc2 = ui.lastItemEditFinished();

        ui.slider("Opacity Start", tr.opacityStart, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc3 = ui.lastItemEditFinished();

        ui.slider("Opacity End", tr.opacityEnd, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc4 = ui.lastItemEditFinished();
        ui.endRow();
        if (tc1 || tc2 || tc3 || tc4) finishContinuous("Edit Trail Color/Opacity");
    }
}

void EditorPanels::drawEffectsAudioDeck(UiContext &ui, Scene &scene, EditorState &state,
                                        UndoStack &undo) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginAudioEdit = [&]() {
        if (recordUndo && !editingAudio_) {
            editingAudio_ = true;
            editBeforeAudio_ = AudioSettingsSnapshot::capture(scene.audio);
        }
    };
    auto finishAudioEdit = [&](std::string lbl) {
        if (recordUndo && editingAudio_) {
            auto after = AudioSettingsSnapshot::capture(scene.audio);
            if (after != editBeforeAudio_) {
                undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                    std::move(lbl), editBeforeAudio_, after));
            }
            editingAudio_ = false;
        }
    };

    ui.sectionHeader("AUDIO MIXER, REVERB & REAL-TIME DSP TELEMETRY");

    const float peakDb = state.audioTelemetry.peakDb;
    const float peak = std::clamp((peakDb + 96.f) / 96.f, 0.f, 1.f);
    char meterTxt[96]{};
    std::snprintf(meterTxt, sizeof(meterTxt), "%s  |  %u voices  |  %.1f dB  (miniaudio)",
                  state.audioDeviceOpen ? "miniaudio LIVE" : "HEADLESS",
                  state.audioTelemetry.activeVoices, double(peakDb));

    ui.beginRow(2, 28.f);
    {
        static constexpr std::array<std::string_view, 5> kReverbs{
            "None (Dry)", "Room", "Hall", "Cave", "Outdoor"};
        int rIdx = int(scene.audio.reverb());
        if (ui.dropdown("fx_aud_rev", "Reverb Preset", rIdx, kReverbs)) {
            beginAudioEdit();
            scene.audio.setReverb(ReverbPreset(rIdx));
            finishAudioEdit("Change Reverb Preset");
        }
    }
    ui.progressBar("Master Output", peak,
                   peak > 0.92f ? ui.theme().danger
                                : (peak > 0.72f ? ui.theme().accent : ui.theme().success),
                   meterTxt);
    ui.endRow();

    ui.separator();

    static constexpr const char *kBusNames[audioBusCount] = {"Master", "SFX", "Music", "Ambient",
                                                             "UI"};
    ui.beginRow(5, 36.f);
    bool anyVolFin = false;
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        AudioBus bus = AudioBus(i);
        float vol = scene.audio.busVolume(bus);
        ui.pushId(int(100 + i));
        if (ui.slider(kBusNames[i], vol, 0.f, 1.5f, "%.2f"))
            scene.audio.setBusVolume(bus, vol);
        if (ui.lastItemEditStarted()) beginAudioEdit();
        if (ui.lastItemEditFinished()) anyVolFin = true;
        ui.popId();
    }
    ui.endRow();
    if (anyVolFin) finishAudioEdit("Edit Audio Bus Volume");

    ui.beginRow(5, 28.f);
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        AudioBus bus = AudioBus(i);
        bool muted = scene.audio.busMuted(bus);
        ui.pushId(int(200 + i));
        if (ui.checkbox(std::string("Mute ") + kBusNames[i], muted)) {
            auto before = AudioSettingsSnapshot::capture(scene.audio);
            scene.audio.setBusMuted(bus, muted);
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                    std::string("Toggle Mute ") + kBusNames[i], before,
                    AudioSettingsSnapshot::capture(scene.audio)));
            }
        }
        ui.popId();
    }
    ui.endRow();

    ui.beginRow(3, 28.f);
    if (ui.button("Reset All Buses (1.0)")) {
        auto before = AudioSettingsSnapshot::capture(scene.audio);
        for (std::size_t i = 0; i < audioBusCount; ++i) {
            scene.audio.setBusVolume(AudioBus(i), 1.f);
            scene.audio.setBusMuted(AudioBus(i), false);
        }
        if (recordUndo) {
            undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                "Reset Audio Mixer", before, AudioSettingsSnapshot::capture(scene.audio)));
        }
    }
    if (ui.button("Stop All Voices"))
        scene.audio.stopAll(0.02f, true);
    ui.valueRow("Music Track", scene.audio.isMusicPlaying() ? "Playing" : "Idle",
                scene.audio.isMusicPlaying() ? ui.theme().success : ui.theme().muted);
    ui.endRow();
}

void EditorPanels::drawTerrainTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                  UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets,
                                  TerrainBrushSettings *terrainBrush) {
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    TerrainBrushSettings localBrush{};
    TerrainBrushSettings &brush = terrainBrush ? *terrainBrush : localBrush;

    if (!ui.beginPanel("p_terrain_body", bounds.x, bounds.y, bounds.w, bounds.h, {}, 0.f,
                       &state.terrainScroll, UiPanelMode::Interactive))
        return;

    Entity tEnt = TerrainBrushTool::resolveActiveTerrain(scene, state.selectedId);
    if (!tEnt) {
        ui.sectionHeader("BLANK-CANVAS TERRAIN & WORLD EDITOR");
        ui.label("Create an editable flat heightfield terrain and sculpt hills, cliffs, rivers, "
                 "4-layer PBR splat textures, holes, water planes, and GPU-instanced foliage.",
                 1.2f, true);
        ui.beginRow(3, 30.f);
        static constexpr std::array<std::string_view, 4> kGridSz{"64 x 64", "128 x 128",
                                                                 "256 x 256", "512 x 512"};
        ui.dropdown("tr_new_sz", "Grid Resolution", state.newTerrainSizeIdx, kGridSz);
        ui.dragFloat("tr_new_cs", "Cell Size (m)", state.newTerrainCellSize, 0.1f, 0.25f, 8.f,
                     "%.2f");
        if (ui.button("+ Create Blank Flat Terrain", 0.f, true)) {
            createEntity(scene, undo, state, CreateEntityKind::Terrain, 0, opt);
            brush.enabled = true;
            state.toasts.push("Blank flat terrain created - Sculpt Mode ON", 2.5f,
                              {0.22, 0.86, 0.62});
        }
        ui.endRow();
        ui.endPanel();
        return;
    }

    auto &ta = *tEnt.get<TerrainComponent>().asset;
    ui.sectionHeader("TERRAIN SCULPT & WORLD EDITOR  -  " + tEnt.name() + " (" +
                     std::to_string(ta.width) + "x" + std::to_string(ta.height) + ", " +
                     std::to_string(int(ta.worldWidth())) + "m)");

    ui.beginRow(4, 28.f);
    ui.toggle("Sculpt / Paint Brush ON", brush.enabled);
    if (ui.button("+ Spawn Water Plane")) {
        TerrainBrushTool::spawnWaterPlane(scene, undo, state, state.terrainWaterY,
                                          std::max(40.f, ta.worldWidth()));
        state.toasts.push("Spawned planar-reflective Water Plane");
    }
    ui.dragFloat("tr_wy", "Water Y", state.terrainWaterY, 0.1f, -50.f, 100.f, "%.2f");
    if (ui.button("Select Terrain"))
        state.selectedId = tEnt.id();
    ui.endRow();

    ui.beginRow(7, 26.f);
    auto modeBtn = [&](const char *lbl, TerrainBrushMode m) {
        if (ui.button(lbl, 0.f, brush.mode == m)) {
            brush.mode = m;
            brush.enabled = true;
        }
    };
    modeBtn("Raise/Lower", TerrainBrushMode::RaiseLower);
    modeBtn("Smooth", TerrainBrushMode::Smooth);
    modeBtn("Flatten", TerrainBrushMode::Flatten);
    modeBtn("Noise", TerrainBrushMode::Noise);
    modeBtn("Hole", TerrainBrushMode::Hole);
    modeBtn("Paint 4L", TerrainBrushMode::Paint);
    modeBtn("Foliage", TerrainBrushMode::FoliageScatter);
    ui.endRow();

    ui.beginRow(4, 36.f);
    ui.slider("Brush Radius (m)", brush.radius, 0.5f, 40.f, "%.1f");
    ui.slider("Strength", brush.strength, 0.05f, 2.0f, "%.2f");
    ui.slider("Falloff", brush.falloff, 0.05f, 0.98f, "%.2f");
    if (brush.mode == TerrainBrushMode::Flatten) {
        ui.dragFloat("tr_flty", "Target Y (Alt+Click)", brush.flattenHeight, 0.1f, -100.f, 200.f,
                     "%.2f");
    } else if (brush.mode == TerrainBrushMode::FoliageScatter) {
        ui.slider("Spacing (m)", brush.foliageSpacing, 0.5f, 12.f, "%.1f");
    } else {
        static constexpr std::array<std::string_view, 4> kLayers{"0: Grass", "1: Dirt", "2: Cliff",
                                                                 "3: Stone"};
        ui.dropdown("tr_pl", "Active Layer", brush.paintLayer, kLayers);
    }
    ui.endRow();

    if (brush.mode == TerrainBrushMode::FoliageScatter) {
        ui.beginRow(4, 28.f);
        static constexpr std::array<std::string_view, 3> kFol{"Pine Tree", "Boulder", "Stone Block"};
        ui.dropdown("tr_fk", "Prop Mesh", brush.foliageKind, kFol);
        ui.slider("Max Slope (deg)", brush.foliageMaxSlopeDeg, 5.f, 75.f, "%.0f");
        ui.checkbox("Align to Normal", brush.foliageAlignNormal);
        ui.label("LMB: Scatter | Shift+LMB: Erase", 1.1f, true);
        ui.endRow();
    } else {
        ui.separator();
        ui.sectionHeader("4-LAYER PBR SPLAT PALETTE & AUTO-PAINT HELPERS");
        static constexpr std::array<std::string_view, 8> kTexNames{
            "None", "Stone", "DirtRoad", "Grass", "CliffRock", "Brick", "Metal", "Checker"};
        ui.beginRow(4, 28.f);
        for (int li = 0; li < 4; ++li) {
            ui.pushId(500 + li);
            int tIdx = int(ta.layers[std::size_t(li)].texture);
            if (ui.dropdown("ly_tex", "L" + std::to_string(li), tIdx, kTexNames)) {
                ta.layers[std::size_t(li)].texture = ProceduralTexture(tIdx);
            }
            ui.popId();
        }
        ui.endRow();

        ui.beginRow(5, 28.f);
        if (ui.button("Fill Active Layer")) {
            TerrainBrushTool::fillLayer(scene, undo, tEnt.id(), brush.paintLayer);
            state.toasts.push("Filled terrain with Layer " + std::to_string(brush.paintLayer));
        }
        if (ui.button("Auto-Paint Cliffs")) {
            TerrainBrushTool::autoPaintSlopes(scene, undo, tEnt.id(), 2, state.terrainSlopeDeg);
            state.toasts.push("Auto-painted steep slopes with Layer 2");
        }
        ui.dragFloat("tr_slp", "Cliff Deg", state.terrainSlopeDeg, 1.f, 10.f, 70.f, "%.0f");
        if (ui.button("Auto-Paint Altitude")) {
            TerrainBrushTool::autoPaintAltitude(scene, undo, tEnt.id(), 0, 3, state.terrainAltSplitY);
            state.toasts.push("Auto-painted altitude split (L0 -> L3)");
        }
        ui.dragFloat("tr_alt", "Split Y", state.terrainAltSplitY, 0.2f, -20.f, 80.f, "%.1f");
        ui.endRow();
    }

    ui.endPanel();
}

namespace {

std::shared_ptr<UiDocument> makeStarterUiDoc() {
    auto doc = std::make_shared<UiDocument>();
    doc->themeName = "darkGlass";

    UiNode root;
    root.type = UiNodeType::Panel;
    root.id = "hud_main";
    root.title = "GAME HUD";
    root.anchor = UiAnchor::TopLeft;
    root.w = 290.f;
    root.h = 220.f;
    root.offsetX = 24.f;
    root.offsetY = 24.f;

    UiNode lbl;
    lbl.type = UiNodeType::Label;
    lbl.id = "lbl_title";
    lbl.text = "SOS UI v2 Live Designer";

    UiNode bar;
    bar.type = UiNodeType::ProgressBar;
    bar.id = "hp_bar";
    bar.label = "Health";
    bar.floatValue = 0.78f;

    UiNode sld;
    sld.type = UiNodeType::Slider;
    sld.id = "vol_slider";
    sld.label = "Master Volume";
    sld.floatValue = 0.8f;
    sld.minValue = 0.f;
    sld.maxValue = 1.f;

    UiNode btn;
    btn.type = UiNodeType::Button;
    btn.id = "btn_play";
    btn.label = "Resume Game";
    btn.highlighted = true;

    root.children.push_back(std::move(lbl));
    root.children.push_back(std::move(bar));
    root.children.push_back(std::move(sld));
    root.children.push_back(std::move(btn));
    doc->nodes.push_back(std::move(root));
    return doc;
}

UiNode *resolveUiNode(std::vector<UiNode> &roots, const std::vector<int> &path) {
    if (path.empty())
        return nullptr;
    std::vector<UiNode> *curList = &roots;
    UiNode *cur = nullptr;
    for (int idx : path) {
        if (idx < 0 || std::size_t(idx) >= curList->size())
            return nullptr;
        cur = &(*curList)[std::size_t(idx)];
        curList = &cur->children;
    }
    return cur;
}

bool removeUiNode(std::vector<UiNode> &roots, const std::vector<int> &path) {
    if (path.empty())
        return false;
    std::vector<UiNode> *curList = &roots;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        int idx = path[i];
        if (idx < 0 || std::size_t(idx) >= curList->size())
            return false;
        curList = &(*curList)[std::size_t(idx)].children;
    }
    int last = path.back();
    if (last < 0 || std::size_t(last) >= curList->size())
        return false;
    curList->erase(curList->begin() + last);
    return true;
}

const char *uiTypeShort(UiNodeType t) {
    switch (t) {
    case UiNodeType::Panel: return "Panel";
    case UiNodeType::Modal: return "Modal";
    case UiNodeType::VStack: return "VStack";
    case UiNodeType::HStack: return "HStack";
    case UiNodeType::Row: return "Row";
    case UiNodeType::Label: return "Label";
    case UiNodeType::Button: return "Button";
    case UiNodeType::Slider: return "Slider";
    case UiNodeType::Toggle: return "Toggle";
    case UiNodeType::Checkbox: return "Checkbox";
    case UiNodeType::ProgressBar: return "ProgressBar";
    case UiNodeType::RadialGauge: return "RadialGauge";
    case UiNodeType::TextInput: return "TextInput";
    default: return "Widget";
    }
}

void drawUiTreeRec(UiContext &ui, const std::vector<UiNode> &list, std::vector<int> &curPath,
                   std::vector<int> &selectedPath, int depth) {
    for (int i = 0; i < int(list.size()); ++i) {
        const auto &n = list[std::size_t(i)];
        curPath.push_back(i);
        bool sel = (curPath == selectedPath);
        bool open = true;
        std::string caption =
            std::string("[") + uiTypeShort(n.type) + "] " + (n.id.empty() ? n.label : n.id);
        ui.pushId(i + depth * 1000);
        auto res = ui.treeNode("utn", caption, depth, !n.children.empty(), open, sel);
        ui.popId();
        if (res.clicked)
            selectedPath = curPath;
        if (!n.children.empty())
            drawUiTreeRec(ui, n.children, curPath, selectedPath, depth + 1);
        curPath.pop_back();
    }
}

} // namespace

void EditorPanels::drawUiDesignerTab(UiContext &ui, EditorState &state, UiRect bounds,
                                     ProjectWorkspace *ws, AssetDatabase *assetDb) {
    if (!state.uiDoc) {
        state.uiDoc = makeStarterUiDoc();
        state.selectedUiPath = {0};
    }
    auto &doc = *state.uiDoc;

    constexpr float kBarH = 30.f;
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    if (ui.buttonAt("uid_prev", {bx, by, 134.f, bh},
                    state.centerMode == 1 ? "Preview: LIVE" : "Open Live Preview",
                    state.centerMode == 1)) {
        state.centerMode = (state.centerMode == 1) ? 0 : 1;
    }
    bx += 140.f;

    static constexpr std::array<const char *, 3> kResLbls{"1280x720", "1920x1080", "390x844"};
    for (int i = 0; i < 3; ++i) {
        if (ui.buttonAt("uid_res_" + std::to_string(i), {bx, by, 76.f, bh}, kResLbls[std::size_t(i)],
                        state.uiPreviewResIdx == i))
            state.uiPreviewResIdx = i;
        bx += 80.f;
    }

    if (ui.buttonAt("uid_new", {bx, by, 86.f, bh}, "+ Template")) {
        state.uiDoc = makeStarterUiDoc();
        state.selectedUiPath = {0};
        state.uiDocPath.clear();
        state.toasts.push("Created starter .ui.json template");
    }
    bx += 92.f;

    if (ui.buttonAt("uid_save", {bx, by, 102.f, bh}, "Save .ui.json", true)) {
        std::string target =
            !state.uiDocPath.empty()
                ? state.uiDocPath
                : (ws && ws->isOpen() ? "Assets/UI/MainHud.ui.json" : "MainHud.ui.json");
        std::string full = (ws && ws->isOpen()) ? ws->resolveUtf8(target) : target;
        auto fsPath = AssetPaths::utf8ToPath(full);
        std::error_code ec;
        if (fsPath.has_parent_path())
            std::filesystem::create_directories(fsPath.parent_path(), ec);
        if (doc.saveFile(fsPath)) {
            state.uiDocPath = ws ? ws->makeRelative(full) : target;
            if (assetDb)
                assetDb->refresh();
            state.toasts.push("Saved " + state.uiDocPath, 2.5f, {0.22, 0.86, 0.62});
            state.log("Saved UI document: " + state.uiDocPath,
                      EditorState::LogEntry::Level::Success);
        }
    }
    bx += 108.f;
    if (ui.buttonAt("uid_rst", {bx, by, 88.f, bh}, "Reset State"))
        doc.resetState();

    const float treeW = std::clamp(bounds.w * 0.28f, 220.f, 340.f);
    UiRect leftPane{bounds.x, bounds.y + kBarH, treeW, std::max(1.f, bounds.h - kBarH)};
    UiRect rightPane{bounds.x + treeW + 1.f, bounds.y + kBarH,
                     std::max(1.f, bounds.w - treeW - 1.f), std::max(1.f, bounds.h - kBarH)};

    // Left: Widget Tree + Add Palette
    if (ui.beginPanel("p_ui_tree", leftPane.x, leftPane.y, leftPane.w, leftPane.h, {}, 0.f,
                      &state.uiTreeScroll, UiPanelMode::Interactive)) {
        static constexpr std::array<std::string_view, 8> kAddW{
            "+ Add Widget...", "Panel", "Button", "Label", "Slider", "Toggle", "ProgressBar",
            "TextInput"};
        int wChoice = 0;
        if (ui.dropdown("uid_addw", {}, wChoice, kAddW) && wChoice > 0) {
            UiNode nw;
            int count = int(doc.nodeCount()) + 1;
            if (wChoice == 1) {
                nw.type = UiNodeType::Panel;
                nw.id = "panel_" + std::to_string(count);
                nw.title = "Panel";
                nw.anchor = UiAnchor::Center;
                nw.w = 260.f;
                nw.h = 180.f;
            } else if (wChoice == 2) {
                nw.type = UiNodeType::Button;
                nw.id = "btn_" + std::to_string(count);
                nw.label = "Action Button";
            } else if (wChoice == 3) {
                nw.type = UiNodeType::Label;
                nw.id = "lbl_" + std::to_string(count);
                nw.text = "New Label";
            } else if (wChoice == 4) {
                nw.type = UiNodeType::Slider;
                nw.id = "sld_" + std::to_string(count);
                nw.label = "Setting";
                nw.floatValue = 0.5f;
            } else if (wChoice == 5) {
                nw.type = UiNodeType::Toggle;
                nw.id = "tog_" + std::to_string(count);
                nw.label = "Enable Feature";
            } else if (wChoice == 6) {
                nw.type = UiNodeType::ProgressBar;
                nw.id = "bar_" + std::to_string(count);
                nw.label = "Stamina";
                nw.floatValue = 0.65f;
            } else if (wChoice == 7) {
                nw.type = UiNodeType::TextInput;
                nw.id = "inp_" + std::to_string(count);
                nw.label = "Player Name";
                nw.placeholder = "Type here...";
            }
            UiNode *sel = resolveUiNode(doc.nodes, state.selectedUiPath);
            if (nw.type != UiNodeType::Panel && sel &&
                (sel->type == UiNodeType::Panel || sel->type == UiNodeType::VStack ||
                 sel->type == UiNodeType::HStack || sel->type == UiNodeType::Row)) {
                sel->children.push_back(std::move(nw));
                state.selectedUiPath.push_back(int(sel->children.size()) - 1);
            } else {
                doc.nodes.push_back(std::move(nw));
                state.selectedUiPath = {int(doc.nodes.size()) - 1};
            }
            doc.resetState();
        }
        ui.separator();
        std::vector<int> curPath;
        drawUiTreeRec(ui, doc.nodes, curPath, state.selectedUiPath, 0);
        ui.endPanel();
    }

    // Right: Selected Widget Inspector
    if (ui.beginPanel("p_ui_props", rightPane.x, rightPane.y, rightPane.w, rightPane.h, {}, 0.f,
                      &state.uiPropScroll, UiPanelMode::Interactive)) {
        UiNode *sel = resolveUiNode(doc.nodes, state.selectedUiPath);
        if (!sel) {
            ui.label("Select a widget in the tree to edit its layout, text, and bindings.", 1.2f,
                     true);
        } else {
            bool mutated = false;
            ui.beginRow(3, 28.f);
            if (ui.textInput("uip_id", "ID", sel->id, 48, "widget_id"))
                mutated = true;
            static constexpr std::array<std::string_view, 4> kThms{"darkGlass", "light", "minimal",
                                                                   "highContrast"};
            int thIdx = 0;
            for (int i = 0; i < 4; ++i)
                if (doc.themeName == kThms[std::size_t(i)])
                    thIdx = i;
            if (ui.dropdown("uip_thm", "Doc Theme", thIdx, kThms)) {
                doc.themeName = std::string(kThms[std::size_t(thIdx)]);
                mutated = true;
            }
            if (ui.button("Delete Node")) {
                removeUiNode(doc.nodes, state.selectedUiPath);
                state.selectedUiPath.clear();
                doc.resetState();
                ui.endRow();
                ui.endPanel();
                return;
            }
            ui.endRow();

            ui.beginRow(2, 28.f);
            if (sel->type == UiNodeType::Panel || sel->type == UiNodeType::Modal) {
                if (ui.textInput("uip_ttl", "Title", sel->title, 64, "Panel Title"))
                    mutated = true;
            } else if (sel->type == UiNodeType::Label || sel->type == UiNodeType::WrappedText) {
                if (ui.textInput("uip_txt", "Text", sel->text, 128, "Label Text"))
                    mutated = true;
            } else {
                if (ui.textInput("uip_lbl", "Label", sel->label, 64, "Control Label"))
                    mutated = true;
            }
            if (ui.checkbox("Visible", sel->visible))
                mutated = true;
            ui.endRow();

            if (sel->type == UiNodeType::Panel || sel->type == UiNodeType::Modal) {
                ui.beginRow(4, 34.f);
                if (ui.dragFloat("uip_w", "Width", sel->w, 4.f, 60.f, 1600.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_h", "Height", sel->h, 4.f, 40.f, 1000.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_ox", "Offset X", sel->offsetX, 2.f, -800.f, 800.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_oy", "Offset Y", sel->offsetY, 2.f, -800.f, 800.f, "%.0f"))
                    mutated = true;
                ui.endRow();

                static constexpr std::array<std::string_view, 10> kAnc{
                    "TopLeft", "TopCenter", "TopRight", "CenterLeft", "Center",
                    "CenterRight", "BottomLeft", "BottomCenter", "BottomRight", "Stretch"};
                int aIdx = sel->anchor ? int(*sel->anchor) : 0;
                if (ui.dropdown("uip_anc", "Anchor", aIdx, kAnc)) {
                    sel->anchor = UiAnchor(aIdx);
                    mutated = true;
                }
            } else if (sel->type == UiNodeType::Slider || sel->type == UiNodeType::ProgressBar ||
                       sel->type == UiNodeType::RadialGauge) {
                ui.beginRow(3, 34.f);
                if (ui.slider("Default Value", sel->floatValue, sel->minValue,
                              std::max(sel->minValue + 0.01f, sel->maxValue), "%.2f"))
                    mutated = true;
                if (ui.dragFloat("uip_min", "Min", sel->minValue, 0.1f, -1000.f, 1000.f, "%.1f"))
                    mutated = true;
                if (ui.dragFloat("uip_max", "Max", sel->maxValue, 0.1f, -1000.f, 1000.f, "%.1f"))
                    mutated = true;
                ui.endRow();
            } else if (sel->type == UiNodeType::Button) {
                if (ui.checkbox("Highlighted (Accent)", sel->highlighted))
                    mutated = true;
            } else if (sel->type == UiNodeType::Toggle || sel->type == UiNodeType::Checkbox) {
                if (ui.checkbox("Default Checked", sel->boolValue))
                    mutated = true;
            }

            if (mutated)
                doc.resetState();
        }
        ui.endPanel();
    }
}

void EditorPanels::drawConsoleTab(UiContext &ui, EditorState &state, UiRect bounds) {
    if (ui.beginPanel("p_console", bounds.x, bounds.y, bounds.w, bounds.h, {}, 0.f,
                      &state.consoleScroll, UiPanelMode::Interactive)) {
        ui.beginRow(4, 24.f);
        if (ui.button("Clear Console", 110.f)) {
            state.consoleLogs.clear();
            Log::clearEntries();
        }
        ui.checkbox("Info", state.consoleShowInfo);
        ui.checkbox("Warn", state.consoleShowWarn);
        ui.checkbox("Error", state.consoleShowError);
        ui.endRow();
        ui.separator();

        for (const auto &sp : Log::recentEntries()) {
            Vec3 col = ui.theme().text;
            const char *prefix = "[INFO] ";
            if (sp.level == sos::LogEntry::Level::Warn) {
                if (!state.consoleShowWarn) continue;
                col = ui.theme().accent;
                prefix = "[WARN] ";
            } else if (sp.level == sos::LogEntry::Level::Error) {
                if (!state.consoleShowError) continue;
                col = ui.theme().danger;
                prefix = "[ERR] ";
            } else {
                if (!state.consoleShowInfo) continue;
                prefix = sp.level == sos::LogEntry::Level::Debug ? "[DBG] " : "[INFO] ";
            }
            ui.valueRow(prefix, sp.message, col);
        }

        for (const auto &entry : state.consoleLogs) {
            Vec3 col = ui.theme().text;
            const char *prefix = "[INFO] ";
            if (entry.level == EditorState::LogEntry::Level::Success) {
                if (!state.consoleShowInfo) continue;
                col = ui.theme().success;
                prefix = "[OK] ";
            } else if (entry.level == EditorState::LogEntry::Level::Warn) {
                if (!state.consoleShowWarn) continue;
                col = ui.theme().accent;
                prefix = "[WARN] ";
            } else if (entry.level == EditorState::LogEntry::Level::Error) {
                if (!state.consoleShowError) continue;
                col = ui.theme().danger;
                prefix = "[ERR] ";
            } else if (!state.consoleShowInfo) {
                continue;
            }
            ui.valueRow(prefix, entry.message, col);
        }
        ui.endPanel();
    }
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
    const float ts = uiTextScale(th, 1.1f);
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
