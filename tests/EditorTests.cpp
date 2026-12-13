#include "editor/EditorCamera.hpp"
#include "editor/EditorPanels.hpp"
#include "editor/EditorState.hpp"
#include "editor/GizmoController.hpp"
#include "editor/PieController.hpp"
#include "editor/UndoStack.hpp"
#include "editor/ViewportPicker.hpp"
#include "game/UiDockLayout.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "render/DebugDraw.hpp"
#include "scene/SceneSerializer.hpp"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace sos;
using namespace sos::editor;

namespace {
int passed = 0;

void check(bool cond, const char *msg) {
    if (!cond)
        throw std::runtime_error(msg);
    ++passed;
}

void testSceneAndSerializerM1() {
    EditorScene s;
    s.buildBlank();

    auto &a = s.spawnWithId(10, "Root", {1, 2, 3});
    a.mesh = MeshComponent{PrimitiveFactory::createCube()};
    a.mesh->sourceTag = "cube";
    a.mesh->maxDrawDistance = 120.f;
    a.mesh->shadowMaxDistance = 60.f;
    a.particles = ParticleEmitterComponent::sparks();
    a.particles->seed = 0xCAFEBABE12345678ull; // > 2^53 to verify lossless 64-bit seed!

    auto &b = s.spawnWithId(25, "Child", {0, 1, 0});
    b.setParent(a.id);

    check(s.nextEntityId() == 26, "nextEntityId advances past spawnWithId");
    bool dupThrew = false;
    try {
        (void)s.spawnWithId(10, "Dup");
    } catch (const std::invalid_argument &) {
        dupThrew = true;
    }
    check(dupThrew, "spawnWithId rejects duplicate IDs");

    // Edit-mode immediate destruction via flushDestroyed()
    b.destroy();
    s.flushDestroyed();
    check(s.find(25) == nullptr, "flushDestroyed removes dead entity outside tick()");
    auto &b2 = s.spawnWithId(25, "ChildRestored", {0, 1, 0});
    b2.setParent(a.id);

    // Custom projection & lighting round-trip
    s.rig.projection = Projection::perspective(Projection::focalFromFovDegrees(72.0), 0.15, 2500.0);
    s.rig.pivotOffset = {0, 1.8, 0};
    s.lighting.planarReflectionInterval = 3;

    std::string json = SceneSerializer::serialize(s);
    EditorScene s2;
    auto res = SceneSerializer::deserialize(json, s2, true, true);
    check(res.ok && res.entitiesLoaded == 2, "ID-preserving deserialize loads both entities");
    check(s2.find(10) != nullptr && s2.find(25) != nullptr, "exact IDs preserved");
    check(s2.find(25)->parentId() == 10, "parent link preserved");
    check(s2.nextEntityId() == 26, "nextEntityId preserved");
    check(s2.find(10)->particles->seed == 0xCAFEBABE12345678ull, "64-bit particle seed lossless");
    check(std::abs(s2.find(10)->particles->stretchFactor - a.particles->stretchFactor) < 1e-4f,
          "sparks stretchFactor preserved");
    check(std::abs(s2.rig.projection.nearPlane - 0.15) < 1e-4 &&
              std::abs(s2.rig.projection.farPlane - 2500.0) < 1e-2,
          "Projection near/far lossless");
    check(s2.lighting.planarReflectionInterval == 3, "planarReflectionInterval preserved");

    // clearExisting == false must NOT overwrite lighting or camera
    s2.lighting.sunIntensity = 2.5f;
    s2.rig.camera.yaw = 1.23;
    auto mergeRes = SceneSerializer::deserialize(json, s2, false, false);
    check(mergeRes.ok && std::abs(s2.lighting.sunIntensity - 2.5f) < 1e-5f &&
              std::abs(s2.rig.camera.yaw - 1.23) < 1e-5,
          "clearExisting=false preserves existing lighting & camera");

    // UTF-8 file save & load round-trip
    auto tmpPath = (std::filesystem::temp_directory_path() / "sos_m1_scene_test.json").u8string();
    std::string utf8Path(reinterpret_cast<const char *>(tmpPath.data()), tmpPath.size());
    check(SceneSerializer::saveFile(utf8Path, s), "saveFile writes UTF-8 path");
    EditorScene s3;
    check(SceneSerializer::loadFile(utf8Path, s3, true).ok, "loadFile reads back UTF-8 path");
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(tmpPath), ec);
}

void testUndoStackAndReparent() {
    EditorScene s;
    s.buildBlank();
    UndoStack undo;
    EditorState state;

    std::uint64_t rootId = EditorPanels::createEntity(s, undo, state, CreateEntityKind::Cube);
    std::uint64_t childId =
        EditorPanels::createEntity(s, undo, state, CreateEntityKind::Sphere, rootId);
    check(s.find(rootId) != nullptr && s.find(childId) != nullptr, "created parent & child");
    check(undo.isDirty(), "creating entities marks UndoStack dirty");

    // Move root
    TransformComponent before = s.find(rootId)->transform;
    s.find(rootId)->transform.position = {4, 2, -3};
    TransformComponent after = s.find(rootId)->transform;
    undo.pushAlreadyExecuted(std::make_unique<TransformCommand>(rootId, before, after));

    // Delete subtree -> Undo -> exact IDs & earlier Transform Undo still work!
    check(EditorPanels::deleteEntity(s, undo, state, rootId), "delete subtree");
    check(s.find(rootId) == nullptr && s.find(childId) == nullptr, "subtree removed");
    check(undo.undo(s), "undo delete subtree");
    check(s.find(rootId) != nullptr && s.find(childId) != nullptr, "subtree IDs restored");
    check(s.find(childId)->parentId() == rootId, "child parent link restored");
    check(undo.undo(s), "undo earlier transform on restored ID");
    check(length(s.find(rootId)->transform.position - before.position) < 1e-5,
          "earlier TransformCommand still targets restored ID");

    // World-preserving Reparent across rotated/scaled parent
    std::uint64_t parentB = EditorPanels::createEntity(s, undo, state, CreateEntityKind::Empty);
    s.find(parentB)->transform.position = {5, 1, 2};
    s.find(parentB)->transform.rotation = {0, 0.7, 0};
    s.find(parentB)->transform.scale = {2, 2, 2};
    Vec3 worldBefore = s.worldTransform(*s.find(childId), false).position;
    check(EditorPanels::reparentEntity(s, undo, state, childId, parentB), "reparent child");
    Vec3 worldAfter = s.worldTransform(*s.find(childId), false).position;
    check(length(worldBefore - worldAfter) < 1e-4, "reparent preserves world position");
    check(undo.undo(s), "undo reparent");
    check(s.find(childId)->parentId() == rootId, "undo restores previous parent");

    // Dirty flag clears when undoing back to saved cursor
    undo.markSaved();
    check(!undo.isDirty(), "markSaved clears dirty");
    EditorPanels::createEntity(s, undo, state, CreateEntityKind::Empty);
    check(undo.isDirty(), "edit sets dirty");
    undo.undo(s);
    check(!undo.isDirty(), "undoing back to save point clears dirty");
}

void testViewportPicker() {
    EditorScene s;
    s.buildBlank();
    EditorCamera cam;
    cam.focusPoint({0, 0, 0}, 3.0);
    FrameSize vp = FrameSize::make({800, 600}, {800, 600}, 1.f);

    // Collider-less non-uniformly scaled cube at origin
    auto &cube = s.spawn("ScaledCube", {0, 0, 0});
    cube.transform.scale = {2.0, 0.5, 1.5};
    cube.mesh = MeshComponent{PrimitiveFactory::createCube()};

    // Negative-scale mesh behind it
    auto &neg = s.spawn("NegMesh", {0, 0, -4});
    neg.transform.scale = {-1.0, 1.0, 1.0};
    neg.mesh = MeshComponent{PrimitiveFactory::createCube()};

    ViewportPicker picker;
    auto sp = cam.worldToScreen({0, 0, 0}, vp);
    auto hit = picker.pick(s, cam, sp.x, sp.y, vp);
    check(hit.entityId == cube.id, "picks nearest collider-less scaled mesh");

    // Light icon priority inside/near mesh
    auto &lamp = s.spawn("Lamp", {0, 0.1, 0});
    lamp.pointLight = PointLightComponent{};
    auto lsp = cam.worldToScreen({0, 0.1, 0}, vp);
    auto lhit = picker.pick(s, cam, lsp.x, lsp.y, vp);
    check(lhit.entityId == lamp.id && lhit.isIcon, "light icon has pick priority");

    // Sky miss returns 0
    auto miss = picker.pick(s, cam, 5.0, 5.0, vp);
    check(miss.entityId == 0, "clicking empty sky returns 0");
}

void testGizmoController() {
    EditorScene s;
    s.buildBlank();
    EditorState state;
    EditorCamera cam;
    cam.focusPoint({0, 0, 0}, 3.0);
    FrameSize vp = FrameSize::make({800, 600}, {800, 600}, 1.f);

    auto &parent = s.spawn("Parent", {1, 0, 0});
    parent.transform.rotation = {0, pi * 0.5, 0};
    auto &e = s.spawn("Target", {0, 0, 0});
    e.setParent(parent.id);
    state.selectedId = e.id;
    state.tool = GizmoTool::Translate;
    state.space = GizmoSpace::World;
    state.snapEnabled = true;
    state.snapTranslate = 0.5f;

    GizmoController gizmo;
    WorldTransform wt = s.worldTransform(e, false);
    double gs = std::clamp(length(wt.position - cam.camera().position) * 0.16, 0.25, 25.0);
    auto pStart = cam.worldToScreen(wt.position + Vec3{gs * 0.6, 0, 0}, vp);
    auto pEnd = cam.worldToScreen(wt.position + Vec3{gs * 0.6 + 1.5, 0, 0}, vp);

    check(gizmo.beginDrag(s, state, cam, pStart.x, pStart.y, vp), "gizmo hits X axis shaft");
    gizmo.updateDrag(s, state, cam, pEnd.x, pEnd.y, vp);
    auto delta = gizmo.endDrag(s);
    check(delta.has_value(), "gizmo drag produces TransformDelta");
    Vec3 worldAfter = s.worldTransform(e, false).position;
    check(std::abs(worldAfter.x - wt.position.x) >= 0.45 &&
              std::abs(worldAfter.y - wt.position.y) < 1e-4,
          "world-axis translate moves parented child along world X");

    DebugDraw dbg;
    gizmo.emitDebug(dbg, s, state, cam);
    check(!dbg.xrayTris.empty(), "gizmo emits macOS-safe solid/ribbon triangles");
}

void testPieController() {
    EditorScene s;
    s.buildDefault();
    EditorState state;
    PieController pie;

    // Select dynamic Hero Cube (id 2 in buildDefault)
    std::uint64_t heroId = 0;
    for (const auto &ep : s.entities())
        if (ep->name == "Hero Cube")
            heroId = ep->id;
    check(heroId != 0, "Hero Cube exists in default scene");
    state.selectedId = heroId;
    Vec3 startPos = s.find(heroId)->transform.position;
    std::uint64_t origNext = s.nextEntityId();

    check(pie.startPlay(s, state), "PIE starts cleanly");
    for (int i = 0; i < 20; ++i)
        s.tick(1.0 / 60.0, {});
    check(s.find(heroId)->transform.position.y < startPos.y - 0.1,
          "Hero Cube falls under gravity during PIE");

    pie.togglePause(state);
    check(state.mode == EditorMode::Paused, "PIE pauses");
    double yBeforeStep = s.find(heroId)->transform.position.y;
    pie.stepFrame(s, state);
    check(s.find(heroId)->transform.position.y < yBeforeStep, "Step advances 1 fixed tick");

    check(pie.stopPlay(s, state), "PIE stops and restores snapshot");
    check(state.mode == EditorMode::Edit, "mode returns to Edit");
    check(state.selectedId == heroId && s.find(heroId) != nullptr, "selection ID preserved");
    check(length(s.find(heroId)->transform.position - startPos) < 1e-5,
          "Hero Cube position restored exactly");
    check(s.nextEntityId() == origNext, "nextEntityId restored exactly");
}

void testUiDockAndEditorPanels() {
    UiContext ui;
    HudCanvas canvas;
    EditorScene s;
    s.buildDefault();
    EditorState state;
    UndoStack undo;
    EditorCamera cam;
    EditorPanels panels;

    // Frame 1: Scene settings view (selectedId == 0)
    UiInput in{};
    in.windowWidth = 1280.f;
    in.windowHeight = 720.f;
    ui.beginFrame(canvas, in);
    auto act = panels.draw(ui, s, state, undo, cam);
    ui.endFrame();

    check(act.dock.center.w >= 240.f && act.dock.center.h >= 160.f, "dock center meets min bounds");
    bool hasExtTex = false;
    for (const auto &it : canvas.items)
        if (it.kind == HudItemKind::ExternalTexture && it.externalSlot == 1)
            hasExtTex = true;
    check(hasExtTex, "EditorPanels emits ExternalTexture slot 1 for live viewport");

    // Frame 2: Selected entity inspector smoke (test every component type)
    auto &full = s.spawn("FullEntity", {0, 1, 0});
    full.mesh = MeshComponent{PrimitiveFactory::createCube()};
    full.mesh->material = MaterialAsset::metal();
    full.pointLight = PointLightComponent::spot({1, 1, 1}, 2.f, 8.f, {0, -1, 0});
    full.collider = ColliderComponent{};
    full.body = RigidBodyComponent{};
    full.reflectionProbe = ReflectionProbeComponent{};
    full.particles = ParticleEmitterComponent::fire();
    state.selectedId = full.id;

    HudCanvas canvas2;
    ui.beginFrame(canvas2, in);
    panels.draw(ui, s, state, undo, cam);
    ui.endFrame();
    check(!canvas2.items.empty(), "Entity inspector renders all M1 component sections cleanly");

    // DragFloat inline commit + drag scrub test
    float val = 1.0f;
    HudCanvas c3;
    UiInput di{};
    di.windowWidth = 400.f;
    di.windowHeight = 300.f;
    di.mouseX = 200.f;
    di.mouseY = 36.f;
    di.mouseDown = true;
    di.mousePressed = true;
    ui.beginFrame(c3, di);
    ui.beginPanel("dp", 10, 10, 300, 120);
    ui.dragFloat("df", "Val", val, 0.1f);
    ui.endPanel();
    ui.endFrame();

    di.mousePressed = false;
    di.mouseX = 220.f; // +20 px drag
    ui.beginFrame(c3, di);
    ui.beginPanel("dp", 10, 10, 300, 120);
    bool scrubbed = ui.dragFloat("df", "Val", val, 0.1f);
    ui.endPanel();
    ui.endFrame();
    check(scrubbed && val > 2.5f, "dragFloat scrubs value smoothly");
}

} // namespace

int main() {
    try {
        testSceneAndSerializerM1();
        testUndoStackAndReparent();
        testViewportPicker();
        testGizmoController();
        testPieController();
        testUiDockAndEditorPanels();
        std::cout << "PASS SosEditorTests (" << passed << " checks)\n";
        return 0;
    } catch (const std::exception &ex) {
        std::cerr << "FAIL SosEditorTests: " << ex.what() << "\n";
        return 1;
    }
}
