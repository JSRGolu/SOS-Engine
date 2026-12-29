#include "panels/PanelCommon.hpp"
#include "ai/NavAgentComponent.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include <algorithm>

namespace sos::editor {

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
    case CreateEntityKind::GltfModel: baseName = "glTF Model"; break;
    case CreateEntityKind::CharacterController: baseName = "Character"; break;
    case CreateEntityKind::NavAgent: baseName = "NavAgent"; break;
    case CreateEntityKind::Camera: baseName = "Camera"; break;
    case CreateEntityKind::Skybox: baseName = "Skybox"; break;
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
        panel_detail::assignPrimitive(mc, 0);
        mc.material = std::make_shared<MaterialAsset>();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Sphere: {
        MeshComponent mc;
        panel_detail::assignPrimitive(mc, 1);
        mc.material = std::make_shared<MaterialAsset>();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Plane: {
        e.transform().position = {0.0, 0.0, 0.0};
        e.transform().scale = {6.0, 1.0, 6.0};
        MeshComponent mc;
        panel_detail::assignPrimitive(mc, 2);
        mc.material = MaterialAsset::stone();
        e.emplace<MeshComponent>(std::move(mc));
        break;
    }
    case CreateEntityKind::Cylinder: {
        MeshComponent mc;
        panel_detail::assignPrimitive(mc, 3);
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
    case CreateEntityKind::GltfModel:
        e.transform().position = {0.0, 0.0, 0.0};
        e.emplace<GltfModelComponent>();
        break;
    case CreateEntityKind::CharacterController:
        e.transform().position = {0.0, 0.0, 0.0};
        e.emplace<CharacterControllerComponent>();
        break;
    case CreateEntityKind::NavAgent:
        e.transform().position = {0.0, 0.0, 0.0};
        e.emplace<NavAgentComponent>();
        break;
    case CreateEntityKind::Camera:
        e.transform().position = {0.0, 2.0, 5.0};
        e.emplace<CameraComponent>();
        break;
    case CreateEntityKind::Skybox:
        e.transform().position = {0.0, 0.0, 0.0};
        e.emplace<SkyboxComponent>();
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
    if (newParentId != 0 &&
        (newParentId == entityId || panel_detail::isDescendantOf(scene, newParentId, entityId)))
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

} // namespace sos::editor
