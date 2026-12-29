#include "PanelCommon.hpp"
#include <array>
#include <vector>

namespace sos::editor {

void EditorPanels::drawHierarchyNode(UiContext &ui, Scene &scene, EditorState &state,
                                     UndoStack &undo, std::uint64_t entityId, int depth,
                                     EditorPanelActions &act, const ProjectWorkspace *ws,
                                     AssetCache *assets) {
    Entity e = scene.find(entityId);
    if (!e)
        return;

    bool hasKids = !e.children().empty();
    bool expanded = state.expandedNodes.count(entityId) > 0;
    std::string label = panel_detail::entityBadgeLabel(e);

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

    // Dropping an entity onto the HIERARCHY title bar unparents it to Root.
    UiRect rootDropRect{bounds.x + 4.f, bounds.y + 2.f, bounds.w - 8.f, 30.f};
    if (auto dropped = ui.acceptDragDrop(rootDropRect, "hierarchy:entity")) {
        try {
            std::uint64_t draggedId = std::stoull(dropped->data);
            reparentEntity(scene, undo, state, draggedId, 0);
        } catch (...) {
        }
    }

    ui.textInput("h_search", {}, state.hierarchySearch, 48, "Filter entities...");
    static constexpr std::array<std::string_view, 16> kCreateOpts{
        "+ Add Entity...", "Cube",          "Sphere",       "Plane",
        "Cylinder",        "Point Light",   "Spot Light",   "Particle Emitter",
        "Ribbon Trail",    "Blank Terrain", "Audio Source", "glTF Model",
        "Camera",          "Skybox (HDRI)", "Character Controller", "NavAgent"};
    static constexpr CreateEntityKind kCreateKinds[16] = {
        CreateEntityKind::Empty,           CreateEntityKind::Cube,
        CreateEntityKind::Sphere,          CreateEntityKind::Plane,
        CreateEntityKind::Cylinder,        CreateEntityKind::PointLight,
        CreateEntityKind::SpotLight,       CreateEntityKind::ParticleEmitter,
        CreateEntityKind::Trail,           CreateEntityKind::Terrain,
        CreateEntityKind::AudioSource,     CreateEntityKind::GltfModel,
        CreateEntityKind::Camera,          CreateEntityKind::Skybox,
        CreateEntityKind::CharacterController, CreateEntityKind::NavAgent};
    int createChoice = 0;
    if (ui.dropdown("h_create", {}, createChoice, kCreateOpts) && createChoice > 0) {
        createEntity(scene, undo, state, kCreateKinds[std::size_t(createChoice)], state.selectedId,
                     opt);
    }
    ui.separator();

    std::vector<std::uint64_t> list;
    for (const auto &ep : scene.entities()) {
        if (!state.hierarchySearch.empty()) {
            if (panel_detail::containsCaseInsensitive(ep.name(), state.hierarchySearch))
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
            auto res = ui.treeNode("tn_f", panel_detail::entityBadgeLabel(e), 0, false, dummy,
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

} // namespace sos::editor
