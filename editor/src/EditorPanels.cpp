#include "editor/EditorPanels.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace sos::editor {
namespace {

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
    for (const Entity *cur = scene.find(candidateId); cur != nullptr;
         cur = cur->parentId() ? scene.find(cur->parentId()) : nullptr) {
        if (cur->id == ancestorId)
            return true;
        if (cur->parentId() == 0)
            break;
    }
    return false;
}

std::string entityBadgeLabel(const Entity &e) {
    const char *tag = "[E] ";
    if (e.pointLight)
        tag = e.pointLight->isSpot() ? "[S] " : "[L] ";
    else if (e.reflectionProbe)
        tag = "[P] ";
    else if (e.particles)
        tag = "[FX] ";
    else if (e.mesh)
        tag = "[M] ";
    return std::string(tag) + e.name;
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

} // namespace

std::uint64_t EditorPanels::createEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                         CreateEntityKind kind, std::uint64_t parentId) {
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
    default: break;
    }

    auto &e = scene.spawn(baseName, {0.0, 0.5, 0.0});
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
        e.mesh = std::move(mc);
        break;
    }
    case CreateEntityKind::Sphere: {
        MeshComponent mc;
        assignPrimitive(mc, 1);
        mc.material = std::make_shared<MaterialAsset>();
        e.mesh = std::move(mc);
        break;
    }
    case CreateEntityKind::Plane: {
        e.transform.position = {0.0, 0.0, 0.0};
        e.transform.scale = {6.0, 1.0, 6.0};
        MeshComponent mc;
        assignPrimitive(mc, 2);
        mc.material = MaterialAsset::stone();
        e.mesh = std::move(mc);
        break;
    }
    case CreateEntityKind::Cylinder: {
        MeshComponent mc;
        assignPrimitive(mc, 3);
        mc.material = std::make_shared<MaterialAsset>();
        e.mesh = std::move(mc);
        break;
    }
    case CreateEntityKind::PointLight:
        e.transform.position = {0.0, 2.5, 0.0};
        e.pointLight = PointLightComponent{{1.0, 0.90, 0.72}, 3.0f, 10.0f};
        break;
    case CreateEntityKind::SpotLight:
        e.transform.position = {0.0, 3.5, 0.0};
        e.pointLight = PointLightComponent::spot({1.0, 0.95, 0.85}, 4.5f, 14.0f, {0, -1, 0});
        break;
    case CreateEntityKind::ReflectionProbe:
        e.transform.position = {0.0, 2.0, 0.0};
        e.reflectionProbe = ReflectionProbeComponent{12.f, 1.f, true};
        break;
    case CreateEntityKind::ParticleEmitter:
        e.transform.position = {0.0, 0.5, 0.0};
        e.particles = ParticleEmitterComponent::fire();
        break;
    default: break;
    }

    std::uint64_t id = e.id;
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, id);
    if (state.mode == EditorMode::Edit)
        undo.pushAlreadyExecuted(
            std::make_unique<CreateEntityCommand>("Create " + baseName, std::move(sub), id, parentId));
    state.selectedId = id;
    return id;
}

std::uint64_t EditorPanels::duplicateEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                            std::uint64_t entityId) {
    const Entity *src = scene.find(entityId);
    if (!src)
        return 0;
    std::uint64_t parentId = src->parentId();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, entityId);
    std::uint64_t newId = SceneSerializer::deserializeEntitySubtree(sub, scene, parentId, false);
    if (Entity *ne = scene.find(newId)) {
        ne->name += " Copy";
        ne->transform.position.x += 0.6;
        std::string newSub = SceneSerializer::serializeEntitySubtree(scene, newId);
        if (state.mode == EditorMode::Edit)
            undo.pushAlreadyExecuted(std::make_unique<CreateEntityCommand>(
                "Duplicate " + src->name, std::move(newSub), newId, parentId));
        state.selectedId = newId;
    }
    return newId;
}

bool EditorPanels::deleteEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                std::uint64_t entityId) {
    Entity *e = scene.find(entityId);
    if (!e)
        return false;
    std::string name = e->name;
    std::uint64_t parentId = e->parentId();
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, entityId);
    if (state.mode == EditorMode::Edit) {
        undo.pushAndExecute(std::make_unique<DeleteSubtreeCommand>("Delete " + name, std::move(sub),
                                                                   entityId, parentId),
                            scene);
    } else {
        e->destroy();
        scene.flushDestroyed();
    }
    if (state.selectedId == entityId || !scene.find(state.selectedId))
        state.selectedId = 0;
    return true;
}

bool EditorPanels::reparentEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                  std::uint64_t entityId, std::uint64_t newParentId) {
    Entity *e = scene.find(entityId);
    if (!e || e->parentId() == newParentId)
        return false;
    if (newParentId != 0 && (newParentId == entityId || isDescendantOf(scene, newParentId, entityId)))
        return false;
    std::uint64_t oldParent = e->parentId();
    TransformComponent oldLocal = e->transform;
    TransformComponent newLocal = computeReparentedLocalTransform(scene, *e, newParentId);
    if (state.mode == EditorMode::Edit) {
        undo.pushAndExecute(
            std::make_unique<ReparentCommand>(entityId, oldParent, oldLocal, newParentId, newLocal),
            scene);
    } else {
        try {
            e->setParent(newParentId);
            e->transform = newLocal;
        } catch (...) {
            return false;
        }
    }
    if (newParentId != 0)
        state.expandedNodes.insert(newParentId);
    return true;
}

EditorPanelActions EditorPanels::draw(UiContext &ui, Scene &scene, EditorState &state,
                                      UndoStack &undo, const EditorCamera &edCam) {
    EditorPanelActions act{};
    ui.theme() = state.resolvedTheme();
    act.dock = UiDockLayout::update(ui, state.dock);

    // Emit the center live HDR 3D viewport texture on slot 1 (rendered in Pass 2 at exact dock.center).
    ui.canvas().externalTexture(act.dock.center.x, act.dock.center.y, act.dock.center.w,
                                act.dock.center.h, 1);

    drawViewportChrome(ui, state, act.dock.center);
    if (state.dock.showLeft && act.dock.left.w > 1.f)
        drawHierarchy(ui, scene, state, undo, act.dock.left, act);
    if (state.dock.showRight && act.dock.right.w > 1.f)
        drawInspector(ui, scene, state, undo, edCam, act.dock.right);
    drawToolbar(ui, state, undo, act);
    drawStatusBar(ui, scene, state, undo, act.dock.statusBar);
    drawMenuBar(ui, scene, state, undo, act);

    state.toasts.draw(ui, UiAnchor::BottomRight, 14.f, state.dock.statusBarHeight + 12.f);
    drawModals(ui, state, act);
    return act;
}

void EditorPanels::drawMenuBar(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                               EditorPanelActions &act) {
    const bool inEdit = (state.mode == EditorMode::Edit);
    if (!ui.beginMenuBar(state.dock.menuBarHeight))
        return;

    if (ui.beginMenu("m_file", "File")) {
        if (ui.menuItem("New Scene", "Ctrl+N", inEdit))
            act.requestNew = true;
        if (ui.menuItem("Open Scene...", "Ctrl+O", inEdit))
            act.requestOpen = true;
        if (ui.menuItem("Save", "Ctrl+S", inEdit))
            act.requestSave = true;
        if (ui.menuItem("Save As...", "Ctrl+Sh+S", inEdit))
            act.requestSaveAs = true;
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
            duplicateEntity(scene, undo, state, state.selectedId);
        if (ui.menuItem("Delete", "Del", state.selectedId != 0))
            deleteEntity(scene, undo, state, state.selectedId);
        if (ui.menuItem("Frame Selected", "F", state.selectedId != 0))
            act.requestFocusSelected = true;
        ui.endMenu();
    }

    if (ui.beginMenu("m_create", "Create")) {
        if (ui.menuItem("Empty Entity"))
            createEntity(scene, undo, state, CreateEntityKind::Empty);
        if (ui.menuItem("Cube"))
            createEntity(scene, undo, state, CreateEntityKind::Cube);
        if (ui.menuItem("Sphere"))
            createEntity(scene, undo, state, CreateEntityKind::Sphere);
        if (ui.menuItem("Plane"))
            createEntity(scene, undo, state, CreateEntityKind::Plane);
        if (ui.menuItem("Cylinder"))
            createEntity(scene, undo, state, CreateEntityKind::Cylinder);
        if (ui.menuItem("Point Light"))
            createEntity(scene, undo, state, CreateEntityKind::PointLight);
        if (ui.menuItem("Spot Light"))
            createEntity(scene, undo, state, CreateEntityKind::SpotLight);
        if (ui.menuItem("Reflection Probe"))
            createEntity(scene, undo, state, CreateEntityKind::ReflectionProbe);
        if (ui.menuItem("Particle Emitter"))
            createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter);
        ui.endMenu();
    }

    if (ui.beginMenu("m_view", "View")) {
        if (ui.menuItem("Show Grid", {}, true, state.showGrid))
            state.showGrid = !state.showGrid;
        if (ui.menuItem("Wireframe", {}, true, state.wireframe))
            state.wireframe = !state.wireframe;
        if (ui.menuItem("Hierarchy Panel", {}, true, state.dock.showLeft))
            state.dock.showLeft = !state.dock.showLeft;
        if (ui.menuItem("Inspector Panel", {}, true, state.dock.showRight))
            state.dock.showRight = !state.dock.showRight;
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

    // Centered PIE controls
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

    // Right-aligned telemetry + dirty badge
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
                                     EditorPanelActions &act) {
    const Entity *e = scene.find(entityId);
    if (!e)
        return;

    bool hasKids = !e->children().empty();
    bool expanded = state.expandedNodes.count(entityId) > 0;
    std::string label = entityBadgeLabel(*e);

    ui.pushId(int(entityId & 0x7FFFFFFFull));
    auto res = ui.treeNode("tn", label, depth, hasKids, expanded, state.selectedId == entityId);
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
        state.hierarchyCtxRect = {ui.input().mouseX, ui.input().mouseY, 178.f, 134.f};
    }

    if (res.open) {
        std::vector<std::uint64_t> kids(e->children().begin(), e->children().end());
        for (auto cid : kids)
            drawHierarchyNode(ui, scene, state, undo, cid, depth + 1, act);
    }
}

void EditorPanels::drawHierarchy(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                 UiRect bounds, EditorPanelActions &act) {
    if (!ui.beginPanel("p_hierarchy", bounds.x, bounds.y, bounds.w, bounds.h, "HIERARCHY", 0.f,
                       &state.hierarchyScroll, UiPanelMode::Interactive))
        return;

    ui.textInput("h_search", {}, state.hierarchySearch, 48, "Filter entities...");
    static constexpr std::array<std::string_view, 9> kCreateOpts{
        "+ Add Entity...", "Cube", "Sphere", "Plane", "Cylinder",
        "Point Light",     "Spot Light", "Reflection Probe", "Particle Emitter"};
    int createChoice = 0;
    if (ui.dropdown("h_create", {}, createChoice, kCreateOpts) && createChoice > 0) {
        createEntity(scene, undo, state, CreateEntityKind(createChoice), state.selectedId);
    }
    ui.separator();

    // Collect roots (or flat filtered list when search query is non-empty).
    std::vector<std::uint64_t> list;
    for (const auto &ep : scene.entities()) {
        if (!ep->active())
            continue;
        if (!state.hierarchySearch.empty()) {
            if (containsCaseInsensitive(ep->name, state.hierarchySearch))
                list.push_back(ep->id);
        } else if (ep->parentId() == 0) {
            list.push_back(ep->id);
        }
    }

    for (auto id : list) {
        if (!state.hierarchySearch.empty()) {
            const Entity *e = scene.find(id);
            if (!e)
                continue;
            bool dummy = false;
            ui.pushId(int(id & 0x7FFFFFFFull));
            auto res = ui.treeNode("tn_f", entityBadgeLabel(*e), 0, false, dummy,
                                   state.selectedId == id);
            ui.popId();
            if (res.clicked)
                state.selectedId = id;
            if (res.doubleClicked) {
                state.selectedId = id;
                act.requestFocusSelected = true;
            }
        } else {
            drawHierarchyNode(ui, scene, state, undo, id, 0, act);
        }
    }

    ui.endPanel();

    // Right-click context popup for Hierarchy actions
    if (state.hierarchyCtxOpen) {
        if (ui.beginPopup("h_ctx", state.hierarchyCtxRect, &state.hierarchyCtxOpen)) {
            std::uint64_t target = state.hierarchyCtxEntity;
            if (ui.button("Create Child Cube")) {
                createEntity(scene, undo, state, CreateEntityKind::Cube, target);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Duplicate")) {
                duplicateEntity(scene, undo, state, target);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Unparent to Root")) {
                reparentEntity(scene, undo, state, target, 0);
                state.hierarchyCtxOpen = false;
            }
            if (ui.button("Delete")) {
                deleteEntity(scene, undo, state, target);
                state.hierarchyCtxOpen = false;
            }
            ui.endPopup();
        }
    }
}

void EditorPanels::drawViewportChrome(UiContext &ui, const EditorState &state, UiRect vp) {
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    const bool playing = state.mode != EditorMode::Edit;
    const bool paused = state.mode == EditorMode::Paused;

    // Subtle colored border in PIE so Play/Pause state is unmistakable
    if (playing) {
        Vec3 borderCol = paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56};
        c.roundedRect(vp.x + 1.f, vp.y + 1.f, std::max(0.f, vp.w - 2.f), std::max(0.f, vp.h - 2.f),
                      {0, 0, 0}, 0.f, 0.f, 3.f, borderCol, 0.92f);
    }

    std::string chip;
    if (state.mode == EditorMode::Edit) {
        chip = "SCENE VIEW  |  RMB+WASD Fly  Alt+LMB Orbit  MMB Pan  F Focus";
    } else if (paused) {
        chip = "PLAY MODE (PAUSED)  |  Inspect Live Scene  |  F5 Stop";
    } else {
        chip = "PLAY MODE  |  Esc Release Cursor  |  F5 Stop";
    }
    const float chipW = std::min(vp.w - 20.f, HudCanvas::measureTextWidth(chip, 1.15f, th.font) + 22.f);
    c.roundedRect(vp.x + 10.f, vp.y + 10.f, chipW, 24.f, th.panelBg, 0.78f, 4.f, 1.f,
                  playing ? (paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56}) : th.border,
                  playing ? 0.85f : 0.28f);
    c.textAligned(vp.x + 18.f, vp.y + 10.f, chipW - 16.f, 24.f, chip, 1.15f, th.text,
                  TextAlign::Start, TextAlign::Center, 0.95f, th.font);
}

void EditorPanels::drawInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                 const EditorCamera &edCam, UiRect bounds) {
    Entity *sel = state.selectedId ? scene.find(state.selectedId) : nullptr;
    if (state.selectedId && !sel)
        state.selectedId = 0;

    std::string title = sel ? "INSPECTOR" : "SCENE SETTINGS";
    if (!ui.beginPanel("p_inspector", bounds.x, bounds.y, bounds.w, bounds.h, title, 0.f,
                       &state.inspectorScroll, UiPanelMode::Interactive))
        return;

    if (sel)
        drawEntityInspector(ui, scene, *sel, state, undo);
    else
        drawSceneInspector(ui, scene, state, undo, edCam);

    ui.endPanel();
}

void EditorPanels::drawEntityInspector(UiContext &ui, Scene &scene, Entity &e, EditorState &state,
                                       UndoStack &undo) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != e.id)) {
            editingEntity_ = true;
            editEntityId_ = e.id;
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(e);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == e.id) {
            std::string after = SceneSerializer::serializeEntity(e);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), e.id, std::move(editBeforeEntityJson_), std::move(after)));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(e);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), e.id, before, std::move(after)));
        }
    };

    ui.valueRow("Entity ID", "#" + std::to_string(e.id), ui.theme().accent);

    // Name edit
    std::string beforeName = SceneSerializer::serializeEntity(e);
    if (ui.textInput("ins_name", "Name", e.name, 64, "Entity")) {
        // Live edit while typing
    }
    if (ui.isTextInputCommitted())
        commitDiscrete("Rename Entity", beforeName);

    // Parent selector (world-preserving reparent)
    std::vector<std::uint64_t> parentIds{0};
    std::vector<std::string> parentLabels{"None (Root)"};
    int curParentIdx = 0;
    for (const auto &ep : scene.entities()) {
        if (!ep->active() || ep->id == e.id || isDescendantOf(scene, ep->id, e.id))
            continue;
        if (ep->id == e.parentId())
            curParentIdx = int(parentIds.size());
        parentIds.push_back(ep->id);
        parentLabels.push_back(ep->name + " (#" + std::to_string(ep->id) + ")");
    }
    std::vector<std::string_view> parentViews;
    parentViews.reserve(parentLabels.size());
    for (const auto &s : parentLabels)
        parentViews.push_back(s);
    if (ui.dropdown("ins_parent", "Parent", curParentIdx, parentViews)) {
        reparentEntity(scene, undo, state, e.id, parentIds[std::size_t(curParentIdx)]);
    }

    ui.separator();

    // --- Transform ---
    if (ui.collapsingHeader("ch_tr", "Transform", openTransform_)) {
        ui.vec3Field("tr_pos", "Position", e.transform.position, 0.05f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Move Entity");

        constexpr double kRadToDeg = 180.0 / pi;
        constexpr double kDegToRad = pi / 180.0;
        Vec3 rotDeg{e.transform.rotation.x * kRadToDeg, e.transform.rotation.y * kRadToDeg,
                    e.transform.rotation.z * kRadToDeg};
        if (ui.vec3Field("tr_rot", "Rotation (deg)", rotDeg, 0.5f, 0.f)) {
            e.transform.rotation = {rotDeg.x * kDegToRad, rotDeg.y * kDegToRad,
                                    rotDeg.z * kDegToRad};
            e.transform.orientation.reset();
        }
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Rotate Entity");

        ui.vec3Field("tr_scl", "Scale", e.transform.scale, 0.02f, 1.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Scale Entity");

        if (ui.button("Reset Transform")) {
            std::string before = SceneSerializer::serializeEntity(e);
            e.transform.position = {};
            e.transform.rotation = {};
            e.transform.scale = {1, 1, 1};
            e.transform.orientation.reset();
            commitDiscrete("Reset Transform", before);
        }
    }

    // --- Mesh & Procedural/Scalar PBR Material ---
    if (e.mesh && ui.collapsingHeader("ch_mesh", "Mesh & Material", openMesh_)) {
        auto &m = *e.mesh;
        static constexpr std::array<std::string_view, 4> kPrims{"Cube", "Sphere", "Plane",
                                                                "Cylinder"};
        int primIdx = detectPrimitiveIndex(m);
        if (ui.dropdown("m_prim", "Primitive", primIdx, kPrims)) {
            std::string before = SceneSerializer::serializeEntity(e);
            assignPrimitive(m, primIdx);
            commitDiscrete("Change Primitive", before);
        }
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Visible", m.visible))
                commitDiscrete("Toggle Visible", before);
        }
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Casts Shadow", m.castsShadow))
                commitDiscrete("Toggle Shadow", before);
        }
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Double Sided", m.doubleSided))
                commitDiscrete("Toggle Double Sided", before);
        }
        ui.colorPicker("m_tint", "Tint", m.tint);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Tint");

        ui.dragFloat("m_em", "Emission", m.emission, 0.05f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Emission");

        ui.dragFloat("m_maxd", "Max Draw Dist", m.maxDrawDistance, 0.5f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Draw Dist");

        if (!m.material) {
            if (ui.button("+ Create PBR Material")) {
                std::string before = SceneSerializer::serializeEntity(e);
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
                std::string before = SceneSerializer::serializeEntity(e);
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

            if (ui.dragFloat("mat_uv", "UV Scale", mat->uvScale, 0.05f, 0.05f, 50.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool uvFin = ui.lastItemEditFinished();

            static constexpr std::array<std::string_view, 8> kTexNames{
                "None", "Stone", "DirtRoad", "Grass", "CliffRock", "Brick", "Metal", "Checker"};
            int texIdx = int(mat->texture);
            if (ui.dropdown("mat_tex", "Procedural Tex", texIdx, kTexNames)) {
                std::string before = SceneSerializer::serializeEntity(e);
                mat->texture = ProceduralTexture(texIdx);
                m.material = mat;
                commitDiscrete("Change Texture", before);
            }
            {
                std::string before = SceneSerializer::serializeEntity(e);
                if (ui.checkbox("Procedural Relief", mat->proceduralRelief)) {
                    m.material = mat;
                    commitDiscrete("Toggle Relief", before);
                }
            }
            {
                std::string before = SceneSerializer::serializeEntity(e);
                if (ui.checkbox("Triplanar", mat->triplanar)) {
                    m.material = mat;
                    commitDiscrete("Toggle Triplanar", before);
                }
            }
            {
                std::string before = SceneSerializer::serializeEntity(e);
                if (ui.checkbox("Planar Water", mat->planarReflection)) {
                    m.material = mat;
                    commitDiscrete("Toggle Planar Water", before);
                }
            }
            static constexpr std::array<std::string_view, 3> kAlpha{"Opaque", "Mask", "Blend"};
            int aIdx = int(mat->alphaMode);
            if (ui.dropdown("mat_am", "Alpha Mode", aIdx, kAlpha)) {
                std::string before = SceneSerializer::serializeEntity(e);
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
            if (baseFin || rghFin || metFin || emFin || uvFin)
                finishContinuous("Edit Material");
        }

        if (ui.button("Remove Mesh")) {
            std::string before = SceneSerializer::serializeEntity(e);
            e.mesh.reset();
            commitDiscrete("Remove Mesh", before);
        }
    }

    // --- Point / Spot Light ---
    if (e.pointLight && ui.collapsingHeader("ch_light", "Point / Spot Light", openLight_)) {
        auto &pl = *e.pointLight;
        bool isSpot = pl.isSpot();
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.toggle("Spotlight Mode", isSpot)) {
                if (isSpot)
                    pl = PointLightComponent::spot(pl.color, pl.intensity, pl.range, {0, -1, 0});
                else {
                    pl.innerConeCos = -2.f;
                    pl.outerConeCos = -2.f;
                }
                commitDiscrete("Toggle Spotlight", before);
            }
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
            float innerDeg = float(std::acos(std::clamp(double(pl.innerConeCos), -1.0, 1.0)) * 180.0 / pi);
            float outerDeg = float(std::acos(std::clamp(double(pl.outerConeCos), -1.0, 1.0)) * 180.0 / pi);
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
            std::string before = SceneSerializer::serializeEntity(e);
            e.pointLight.reset();
            commitDiscrete("Remove Light", before);
        }
    }

    // --- Collider ---
    if (e.collider && ui.collapsingHeader("ch_col", "Collider", openCollider_)) {
        auto &col = *e.collider;
        static constexpr std::array<std::string_view, 3> kShapes{"Box", "Sphere", "Capsule"};
        int sIdx = int(col.shape);
        if (ui.dropdown("col_shp", "Shape", sIdx, kShapes)) {
            std::string before = SceneSerializer::serializeEntity(e);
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
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Is Trigger", col.isTrigger))
                commitDiscrete("Toggle Trigger", before);
        }
        if (ui.button("Remove Collider")) {
            std::string before = SceneSerializer::serializeEntity(e);
            e.collider.reset();
            commitDiscrete("Remove Collider", before);
        }
    }

    // --- RigidBody ---
    if (e.body && ui.collapsingHeader("ch_rb", "RigidBody", openBody_)) {
        auto &rb = *e.body;
        bool kinematic = rb.inverseMass <= 1e-9;
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Kinematic (Static)", kinematic)) {
                rb.inverseMass = kinematic ? 0.0 : 1.0;
                commitDiscrete("Toggle Kinematic", before);
            }
        }
        if (!kinematic) {
            float mass = float(1.0 / std::max(1e-5, rb.inverseMass));
            if (ui.dragFloat("rb_m", "Mass", mass, 0.1f, 0.05f, 10000.f, "%.2f"))
                rb.inverseMass = 1.0 / std::max(0.05, double(mass));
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
            std::string before = SceneSerializer::serializeEntity(e);
            e.body.reset();
            commitDiscrete("Remove RigidBody", before);
        }
    }

    // --- Reflection Probe ---
    if (e.reflectionProbe && ui.collapsingHeader("ch_rp", "Reflection Probe", openProbe_)) {
        auto &rp = *e.reflectionProbe;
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
            std::string before = SceneSerializer::serializeEntity(e);
            e.reflectionProbe.reset();
            commitDiscrete("Remove Probe", before);
        }
    }

    // --- Particle Emitter (M1 core controls) ---
    if (e.particles && ui.collapsingHeader("ch_pt", "Particle Emitter", openParticles_)) {
        auto &pt = *e.particles;
        static constexpr std::array<std::string_view, 5> kPtPre{"Preset...", "Fire", "Smoke",
                                                                "Sparks", "Rain"};
        int pIdx = 0;
        if (ui.dropdown("pt_pre", "Preset", pIdx, kPtPre) && pIdx > 0) {
            std::string before = SceneSerializer::serializeEntity(e);
            if (pIdx == 1) pt = ParticleEmitterComponent::fire();
            else if (pIdx == 2) pt = ParticleEmitterComponent::smoke();
            else if (pIdx == 3) pt = ParticleEmitterComponent::sparks();
            else if (pIdx == 4) pt = ParticleEmitterComponent::rain();
            commitDiscrete("Particle Preset", before);
        }
        {
            std::string before = SceneSerializer::serializeEntity(e);
            if (ui.checkbox("Playing", pt.playing))
                commitDiscrete("Toggle Particles", before);
        }
        ui.dragFloat("pt_rate", "Rate (/s)", pt.rate, 1.f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Rate");

        ui.colorPicker("pt_cs", "Color Start", pt.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Color");

        ui.colorPicker("pt_ce", "Color End", pt.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle End Color");

        if (ui.button("Remove Particles")) {
            std::string before = SceneSerializer::serializeEntity(e);
            e.particles.reset();
            commitDiscrete("Remove Particles", before);
        }
    }

    ui.separator();

    // --- Add Component ---
    static constexpr std::array<std::string_view, 7> kAddComps{
        "+ Add Component...", "Mesh (Cube)", "Point Light", "Collider (Box)",
        "RigidBody",          "Reflection Probe", "Particle Emitter"};
    int addChoice = 0;
    if (ui.dropdown("ins_add", {}, addChoice, kAddComps) && addChoice > 0) {
        std::string before = SceneSerializer::serializeEntity(e);
        if (addChoice == 1 && !e.mesh) {
            MeshComponent mc;
            assignPrimitive(mc, 0);
            mc.material = std::make_shared<MaterialAsset>();
            e.mesh = std::move(mc);
        } else if (addChoice == 2 && !e.pointLight) {
            e.pointLight = PointLightComponent{};
        } else if (addChoice == 3 && !e.collider) {
            e.collider = ColliderComponent{};
        } else if (addChoice == 4 && !e.body) {
            e.body = RigidBodyComponent{};
        } else if (addChoice == 5 && !e.reflectionProbe) {
            e.reflectionProbe = ReflectionProbeComponent{};
        } else if (addChoice == 6 && !e.particles) {
            e.particles = ParticleEmitterComponent::fire();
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
                scene.rig.projection.focal, double(nearP), std::max(double(nearP) + 1.0, double(farP)));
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

        if (ui.checkbox("Shadows", l.shadows)) {
            beginSceneEdit();
            finishSceneEdit("Toggle Shadows");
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
        if (ui.checkbox("Bloom", l.post.bloom)) {
            beginSceneEdit();
            finishSceneEdit("Toggle Bloom");
        }
        if (ui.checkbox("Ambient Occlusion", l.post.ambientOcclusion)) {
            beginSceneEdit();
            finishSceneEdit("Toggle SSAO");
        }
    }
}

void EditorPanels::drawStatusBar(UiContext &ui, const Scene &scene, const EditorState &state,
                                 const UndoStack &undo, UiRect bounds) {
    ui.registerHitRect(bounds);
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bounds.x, bounds.y, bounds.w, bounds.h, th.headerBg, 0.98f);
    c.rect(bounds.x, bounds.y, bounds.w, 1.f, th.border, std::max(0.20f, th.borderAlpha));

    std::string sceneLabel =
        state.currentScenePath.empty() ? "Untitled Scene" : state.currentScenePath;
    if (undo.isDirty())
        sceneLabel += " *";

    std::size_t activeCount = 0;
    for (const auto &ep : scene.entities())
        if (ep->active())
            ++activeCount;

    std::string selStr = "None";
    if (const Entity *e = scene.find(state.selectedId))
        selStr = e->name + " (#" + std::to_string(e->id) + ")";

    std::string leftTxt = sceneLabel + "   |   Entities: " + std::to_string(activeCount) +
                          "   |   Selected: " + selStr;
    c.textAligned(bounds.x + 10.f, bounds.y, bounds.w * 0.72f, bounds.h, leftTxt, 1.1f, th.muted,
                  TextAlign::Start, TextAlign::Center, 0.95f, th.font);

    char rightTxt[64]{};
    std::snprintf(rightTxt, sizeof(rightTxt), "SOS Studio M1  |  %.1f ms", double(state.frameMs));
    c.textAligned(bounds.x + bounds.w * 0.72f, bounds.y, bounds.w * 0.28f - 10.f, bounds.h,
                  rightTxt, 1.1f, th.accent, TextAlign::End, TextAlign::Center, 0.95f, th.font);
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
            ui.textInput("pm_in", "Path", state.pathModalBuffer, 240, "scene.sos.json");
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
}

} // namespace sos::editor
