#include "ai/NavAgentComponent.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "editor/AssetActions.hpp"
#include "editor/AssetDatabase.hpp"
#include "editor/DebugVisualizer.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorPanels.hpp"
#include "editor/EditorState.hpp"
#include "editor/GizmoController.hpp"
#include "editor/PieController.hpp"
#include "editor/ProjectExporter.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "editor/TerrainBrushTool.hpp"
#include "editor/UndoStack.hpp"
#include "editor/ViewportPicker.hpp"
#include "game/DataDrivenScene.hpp"
#include "game/UiDockLayout.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "render/DebugDraw.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TimeOfDay.hpp"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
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

    Entity a = s.spawnWithId(10, "Root", {1, 2, 3});
    {
        MeshComponent mc{};
        mc.asset = PrimitiveFactory::createCube();
        mc.sourceTag = "cube";
        mc.maxDrawDistance = 120.f;
        mc.shadowMaxDistance = 60.f;
        a.emplace<MeshComponent>(std::move(mc));
    }
    auto &aPart = a.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::sparks());
    aPart.seed = 0xCAFEBABE12345678ull; // > 2^53 to verify lossless 64-bit seed!

    Entity b = s.spawnWithId(25, "Child", {0, 1, 0});
    b.setParent(a.id());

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
    check(!s.find(25), "flushDestroyed removes dead entity outside tick()");
    Entity b2 = s.spawnWithId(25, "ChildRestored", {0, 1, 0});
    b2.setParent(a.id());

    // Custom projection & lighting round-trip
    s.rig.projection = Projection::perspective(Projection::focalFromFovDegrees(72.0), 0.15, 2500.0);
    s.rig.pivotOffset = {0, 1.8, 0};
    s.lighting.planarReflectionInterval = 3;

    std::string json = SceneSerializer::serialize(s);
    EditorScene s2;
    auto res = SceneSerializer::deserialize(json, s2, true, true);
    check(res.ok && res.entitiesLoaded == 2, "ID-preserving deserialize loads both entities");
    check(bool(s2.find(10)) && bool(s2.find(25)), "exact IDs preserved");
    check(s2.find(25).parentId() == 10, "parent link preserved");
    check(s2.nextEntityId() == 26, "nextEntityId preserved");
    check(s2.find(10).get<ParticleEmitterComponent>().seed == 0xCAFEBABE12345678ull,
          "64-bit particle seed lossless");
    check(std::abs(s2.find(10).get<ParticleEmitterComponent>().stretchFactor -
                   aPart.stretchFactor) < 1e-4f,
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
    check(bool(s.find(rootId)) && bool(s.find(childId)), "created parent & child");
    check(undo.isDirty(), "creating entities marks UndoStack dirty");

    // Move root
    TransformComponent before = s.find(rootId).transform();
    s.find(rootId).transform().position = {4, 2, -3};
    TransformComponent after = s.find(rootId).transform();
    undo.pushAlreadyExecuted(std::make_unique<TransformCommand>(rootId, before, after));

    // Delete subtree -> Undo -> exact IDs & earlier Transform Undo still work!
    check(EditorPanels::deleteEntity(s, undo, state, rootId), "delete subtree");
    check(!s.find(rootId) && !s.find(childId), "subtree removed");
    check(undo.undo(s), "undo delete subtree");
    check(bool(s.find(rootId)) && bool(s.find(childId)), "subtree IDs restored");
    check(s.find(childId).parentId() == rootId, "child parent link restored");
    check(undo.undo(s), "undo earlier transform on restored ID");
    check(length(s.find(rootId).transform().position - before.position) < 1e-5,
          "earlier TransformCommand still targets restored ID");

    // World-preserving Reparent across rotated/scaled parent
    std::uint64_t parentB = EditorPanels::createEntity(s, undo, state, CreateEntityKind::Empty);
    s.find(parentB).transform().position = {5, 1, 2};
    s.find(parentB).transform().rotation = {0, 0.7, 0};
    s.find(parentB).transform().scale = {2, 2, 2};
    Vec3 worldBefore = s.worldTransform(s.find(childId), false).position;
    check(EditorPanels::reparentEntity(s, undo, state, childId, parentB), "reparent child");
    Vec3 worldAfter = s.worldTransform(s.find(childId), false).position;
    check(length(worldBefore - worldAfter) < 1e-4, "reparent preserves world position");
    check(undo.undo(s), "undo reparent");
    check(s.find(childId).parentId() == rootId, "undo restores previous parent");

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
    Entity cube = s.spawn("ScaledCube", {0, 0, 0});
    cube.transform().scale = {2.0, 0.5, 1.5};
    {
        MeshComponent mc{};
        mc.asset = PrimitiveFactory::createCube();
        cube.emplace<MeshComponent>(std::move(mc));
    }

    // Negative-scale mesh behind it
    Entity neg = s.spawn("NegMesh", {0, 0, -4});
    neg.transform().scale = {-1.0, 1.0, 1.0};
    {
        MeshComponent mc{};
        mc.asset = PrimitiveFactory::createCube();
        neg.emplace<MeshComponent>(std::move(mc));
    }

    ViewportPicker picker;
    auto sp = cam.worldToScreen({0, 0, 0}, vp);
    auto hit = picker.pick(s, cam, sp.x, sp.y, vp);
    check(hit.entityId == cube.id(), "picks nearest collider-less scaled mesh");

    // Light icon priority inside/near mesh
    Entity lamp = s.spawn("Lamp", {0, 0.1, 0});
    lamp.emplace<PointLightComponent>();
    auto lsp = cam.worldToScreen({0, 0.1, 0}, vp);
    auto lhit = picker.pick(s, cam, lsp.x, lsp.y, vp);
    check(lhit.entityId == lamp.id() && lhit.isIcon, "light icon has pick priority");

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

    Entity parent = s.spawn("Parent", {1, 0, 0});
    parent.transform().rotation = {0, pi * 0.5, 0};
    Entity e = s.spawn("Target", {0, 0, 0});
    e.setParent(parent.id());
    state.selectedId = e.id();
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
        if (ep.name() == "Hero Cube")
            heroId = ep.id();
    check(heroId != 0, "Hero Cube exists in default scene");
    state.selectedId = heroId;
    Vec3 startPos = s.find(heroId).transform().position;
    std::uint64_t origNext = s.nextEntityId();

    check(pie.startPlay(s, state), "PIE starts cleanly");
    for (int i = 0; i < 20; ++i)
        s.tick(1.0 / 60.0, {});
    check(s.find(heroId).transform().position.y < startPos.y - 0.1,
          "Hero Cube falls under gravity during PIE");

    pie.togglePause(state);
    check(state.mode == EditorMode::Paused, "PIE pauses");
    double yBeforeStep = s.find(heroId).transform().position.y;
    pie.stepFrame(s, state);
    check(s.find(heroId).transform().position.y < yBeforeStep, "Step advances 1 fixed tick");

    check(pie.stopPlay(s, state), "PIE stops and restores snapshot");
    check(state.mode == EditorMode::Edit, "mode returns to Edit");
    check(state.selectedId == heroId && bool(s.find(heroId)), "selection ID preserved");
    check(length(s.find(heroId).transform().position - startPos) < 1e-5,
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
    Entity full = s.spawn("FullEntity", {0, 1, 0});
    {
        MeshComponent mc{};
        mc.asset = PrimitiveFactory::createCube();
        mc.material = MaterialAsset::metal();
        full.emplace<MeshComponent>(std::move(mc));
    }
    full.emplace<PointLightComponent>(
        PointLightComponent::spot({1, 1, 1}, 2.f, 8.f, {0, -1, 0}));
    full.emplace<ColliderComponent>();
    full.emplace<RigidBodyComponent>();
    full.emplace<ReflectionProbeComponent>();
    full.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
    state.selectedId = full.id();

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

void writeTinyBmp(const std::filesystem::path &p) {
    // Valid 2x2 24-bit uncompressed BMP (54-byte header + 16 bytes pixel data)
    std::uint8_t bmp[70]{};
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[2] = 70; // file size
    bmp[10] = 54; // pixel offset
    bmp[14] = 40; // DIB header size
    bmp[18] = 2;  // width
    bmp[22] = 2;  // height
    bmp[26] = 1;  // planes
    bmp[28] = 24; // bpp
    for (int i = 54; i < 70; ++i)
        bmp[i] = 200;
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char *>(bmp), sizeof(bmp));
}

void writeTinyWav(const std::filesystem::path &p) {
    // Valid 16-bit mono 44100Hz WAV with 16 samples
    const std::uint32_t dataBytes = 32;
    const std::uint32_t riffSize = 36 + dataBytes;
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char *>(&v), 2); };
    auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char *>(&v), 4); };
    f.write("RIFF", 4); u32(riffSize); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
    f.write("data", 4); u32(dataBytes);
    for (int i = 0; i < 16; ++i)
        u16(std::uint16_t(i * 500));
}

void testMilestone2WorkspaceAssetsAndSerialization() {
    auto tmpRoot = std::filesystem::temp_directory_path() / "sos_m2_editor_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);

    ProjectWorkspace ws;
    check(ws.createProject(AssetPaths::pathToUtf8(tmpRoot), "TestGame"), "create .sosproj");
    check(ws.isOpen() && std::filesystem::is_directory(tmpRoot / "Assets" / "Models"),
          "scaffolds project folders");

    // Reopen .sosproj manifest cleanly
    ProjectWorkspace ws2;
    check(ws2.openProject(ws.projectFilePath()) && ws2.manifest().name == "TestGame",
          "openProject reloads .sosproj manifest");

    // Create tiny .obj model, .bmp texture, and .wav audio inside Assets/
    {
        std::ofstream obj(tmpRoot / "Assets" / "Models" / "tri.obj", std::ios::binary);
        obj << "o Tri\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nf 1/1 2/2 3/3\n";
    }
    writeTinyBmp(tmpRoot / "Assets" / "Textures" / "brick.bmp");
    writeTinyWav(tmpRoot / "Assets" / "Audio" / "ping.wav");

    // Create reusable material asset
    std::string matRel = AssetActions::createMaterialAsset(ws, "Copper", 3);
    check(!matRel.empty(), "creates .sosmat.json material asset");

    AssetDatabase db;
    db.setRoot(ws.rootDir());
    auto models = db.query("", "", int(AssetKind::Model));
    auto textures = db.query("", "", int(AssetKind::Texture));
    auto mats = db.query("", "", int(AssetKind::Material));
    auto wavs = db.query("", "", int(AssetKind::Audio));
    check(models.size() == 1 && textures.size() == 1 && mats.size() == 1 && wavs.size() == 1,
          "AssetDatabase classifies Model, Texture, Material, and Audio files");

    // Thumbnail decode check
    auto thumb = db.thumbnailFor(*textures[0], ws);
    check(thumb && thumb->valid() && thumb->width == 64 && thumb->topDown,
          "AssetDatabase builds 64x64 top-down thumbnail");

    // Spawn model, assign 6-channel textures, apply material, assign audio, save prefab & scene!
    EditorScene s;
    s.buildBlank();
    UndoStack undo;
    EditorState state;
    AssetCache cache;

    std::uint64_t mRoot = AssetActions::spawnModelAsset(
        s, undo, state, ws, cache, "Assets/Models/tri.obj", {2.0, 0.0, -1.0});
    check(mRoot != 0 && bool(s.find(mRoot)), "spawns OBJ model asset");

    // Find mesh child (ObjLoader creates a node entity under root)
    std::uint64_t meshEntId =
        s.find(mRoot).has<MeshComponent>() ? mRoot : s.find(mRoot).children()[0];
    check(s.find(meshEntId) && s.find(meshEntId).has<MeshComponent>() &&
              s.find(meshEntId).get<MeshComponent>().sourceTag.rfind("asset:", 0) == 0,
          "spawnInto tags MeshComponent with project-relative asset: sourceTag");

    check(AssetActions::applyMaterialAssetToEntity(s, undo, state, ws, cache, meshEntId, matRel),
          "applies .sosmat.json material asset");
    check(AssetActions::assignTextureToMaterialSlot(s, undo, state, ws, cache, meshEntId,
                                                    MaterialTextureSlot::Albedo,
                                                    "Assets/Textures/brick.bmp"),
          "assigns custom Albedo texture");
    check(AssetActions::assignTextureToMaterialSlot(s, undo, state, ws, cache, meshEntId,
                                                    MaterialTextureSlot::Normal,
                                                    "Assets/Textures/brick.bmp"),
          "assigns custom Normal texture");
    check(AssetActions::assignAudioToEntity(s, undo, state, ws, cache, mRoot,
                                            "Assets/Audio/ping.wav"),
          "assigns AudioSourceComponent clip");
    s.audio.setReverb(ReverbPreset::Hall);
    s.audio.setBusVolume(AudioBus::Music, 0.45f);

    // Save & reload full scene into fresh Scene + AssetCache
    std::string scenePath = ws.resolveUtf8("Scenes/Level1.sos.json");
    check(SceneSerializer::saveFile(scenePath, s, ws.rootDir()), "saves M2 scene");
    EditorScene loaded;
    AssetCache freshCache;
    auto loadRes =
        SceneSerializer::loadFile(scenePath, loaded, true, ws.serializeOptions(&freshCache, true));
    check(loadRes.ok && bool(loaded.find(meshEntId)), "reloads M2 scene with IDs");
    Entity le = loaded.find(meshEntId);
    const auto *leMesh = le ? le.tryGet<MeshComponent>() : nullptr;
    check(leMesh && leMesh->asset && !leMesh->asset->empty(),
          "OBJ mesh geometry restored from asset: sourceTag");
    check(leMesh && leMesh->material && leMesh->material->customAlbedo &&
              leMesh->material->customNormal,
          "6-channel custom textures restored on scene load");
    Entity la = loaded.find(mRoot);
    const auto *laAud = la ? la.tryGet<AudioSourceComponent>() : nullptr;
    check(la && laAud && !laAud->clipPath.empty(),
          "AudioSourceComponent clipPath restored on scene load");
    check(loaded.audio.reverb() == ReverbPreset::Hall &&
              std::abs(loaded.audio.busVolume(AudioBus::Music) - 0.45f) < 1e-4f,
          "SceneAudio reverb and bus volumes restored");

    // Save Prefab & instantiate at new position + Undo!
    std::string pfbRel = AssetActions::saveSelectionAsPrefab(s, ws, mRoot, "TriPrefab");
    check(!pfbRel.empty(), "saves .sosprefab.json");
    std::uint64_t instId = AssetActions::instantiatePrefabAsset(
        s, undo, state, ws, cache, pfbRel, {8.0, 1.0, 4.0});
    check(instId != 0 && length(s.find(instId).transform().position - Vec3{8, 1, 4}) < 1e-4,
          "instantiates prefab at target position");
    check(undo.undo(s) && !s.find(instId), "Undo removes instantiated prefab");

    // Unified UiContext Drag-and-Drop test
    UiContext ui;
    HudCanvas c;
    UiInput di{};
    di.windowWidth = 600.f;
    di.windowHeight = 400.f;
    UiRect srcR{10, 10, 80, 40};
    UiRect dstR{200, 10, 120, 80};

    di.mouseX = 30.f; di.mouseY = 25.f; di.mouseDown = true; di.mousePressed = true;
    ui.beginFrame(c, di);
    ui.beginDragSource("src", srcR, {"asset:model", "Assets/Models/tri.obj", "tri.obj"});
    ui.endFrame();

    di.mousePressed = false; di.mouseX = 240.f; di.mouseY = 40.f;
    ui.beginFrame(c, di);
    check(ui.hasActiveDrag("asset:model"), "drag becomes active past 5px threshold");
    auto midDrop = ui.acceptDragDrop(dstR, "asset:model");
    check(!midDrop.has_value(), "does not drop before release");
    ui.endFrame();

    di.mouseDown = false; di.mouseReleased = true;
    ui.beginFrame(c, di);
    auto finalDrop = ui.acceptDragDrop(dstR, "asset:model");
    check(finalDrop.has_value() && finalDrop->data == "Assets/Models/tri.obj",
          "delivers drag payload on release over drop target");
    ui.endFrame();

    // Headless smoke draw of full M2 Studio UI (Assets tab + Console tab + 6-channel Inspector)
    EditorCamera cam;
    EditorPanels panels;
    state.selectedId = meshEntId;
    state.dock.showBottom = true;
    state.bottomTab = 0;
    HudCanvas fullCanvas;
    UiInput fi{};
    fi.windowWidth = 1440.f;
    fi.windowHeight = 900.f;
    ui.beginFrame(fullCanvas, fi);
    panels.draw(ui, s, state, undo, cam, &ws, &db, &cache);
    ui.endFrame();
    check(!fullCanvas.items.empty(), "M2 Assets Window + 6-channel Inspector render cleanly");

    state.bottomTab = 4;
    state.log("Hello Console", EditorState::LogEntry::Level::Info);
    HudCanvas conCanvas;
    ui.beginFrame(conCanvas, fi);
    panels.draw(ui, s, state, undo, cam, &ws, &db, &cache);
    ui.endFrame();
    check(!conCanvas.items.empty(), "M2 Console tab renders cleanly");

    std::filesystem::remove_all(tmpRoot, ec);
}

void testMilestone3EffectsAtmosphereAndAudio() {
    // 1. ParticleEmitterComponent::prewarm / restart / setSeed determinism
    ParticleEmitterComponent a = ParticleEmitterComponent::fire();
    ParticleEmitterComponent b = ParticleEmitterComponent::fire();
    a.setSeed(42);
    b.setSeed(42);
    a.prewarm(1.0, {0, 1, 0});
    b.prewarm(1.0, {0, 1, 0});
    check(!a.live.empty() && a.live.size() == b.live.size(),
          "prewarm populates particles deterministically");
    check(length(a.live.front().position - b.live.front().position) < 1e-6,
          "same seed produces identical particle positions");
    a.restart();
    check(a.live.empty() && !a.rngInit, "restart clears live particles and resets RNG");
    a.prewarm(1.0, {0, 1, 0});
    check(a.live.size() == b.live.size() &&
              length(a.live.front().position - b.live.front().position) < 1e-6,
          "restart + prewarm reproduces exact deterministic stream");

    // 2. Scene::stepEffects advances particles & trails WITHOUT stepping physics bodies
    EditorScene s;
    s.buildBlank();
    Entity rbEnt = s.spawn("FallingBox", {0, 5, 0});
    rbEnt.emplace<RigidBodyComponent>();
    Entity fxEnt = s.spawn("VfxNode", {1, 2, 0});
    fxEnt.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
    fxEnt.emplace<TrailComponent>();
    Entity probeEnt = s.spawn("Probe", {0, 2, 0});
    probeEnt.emplace<ReflectionProbeComponent>(12.f, 1.f, false);

    for (int i = 0; i < 10; ++i) {
        fxEnt.transform().position.x += 0.2f;
        s.stepEffects(1.0 / 60.0);
    }
    check(std::abs(rbEnt.transform().position.y - 5.0) < 1e-9,
          "stepEffects does not simulate physics bodies");
    check(!fxEnt.get<ParticleEmitterComponent>().live.empty(),
          "stepEffects advances particle emitters");
    check(fxEnt.get<TrailComponent>().points.size() >= 3, "stepEffects advances ribbon trails");

    // 3. Scene::invalidateReflectionProbes marks probes dirty
    check(!probeEnt.get<ReflectionProbeComponent>().dirty, "probe starts clean");
    s.invalidateReflectionProbes();
    check(probeEnt.get<ReflectionProbeComponent>().dirty,
          "invalidateReflectionProbes marks probe dirty");

    // 4. TimeOfDay::apply respects autoEnableNightStars=false while default true sets it
    SceneLighting lit{};
    lit.nightStars = false;
    TimeOfDay::apply(lit, 0.0, 0.32, false);
    check(!lit.nightStars, "TimeOfDay(autoEnableNightStars=false) preserves user nightStars=false");
    TimeOfDay::apply(lit, 0.0, 0.32, true);
    check(lit.nightStars, "TimeOfDay(autoEnableNightStars=true) enables nightStars at midnight");

    // 5. SceneAudio bus state + Edit-Mode sync (allowPlayOnStart=false) + musicVolume
    s.audio.setBusVolume(AudioBus::Sfx, 0.75f);
    s.audio.setBusMuted(AudioBus::Ambience, true);
    check(std::abs(s.audio.busVolume(AudioBus::Sfx) - 0.75f) < 1e-4f &&
              s.audio.busMuted(AudioBus::Ambience),
          "SceneAudio bus volume & mute track state cleanly");
    s.audio.setBusVolume(AudioBus::Sfx, 1.f);
    s.audio.setBusMuted(AudioBus::Ambience, false);

    Entity audEnt = s.spawn("Ambience", {0, 1, 0});
    {
        AudioSourceComponent asc;
        asc.clipPath = "Assets/Audio/ping.wav";
        asc.playOnStart = true;
        asc.loop = true;
        audEnt.emplace<AudioSourceComponent>(std::move(asc));
    }

    EditorCamera edCam;
    s.audio.sync(s, 1.0 / 60.0, false, &edCam.camera());
    check(!audEnt.get<AudioSourceComponent>().startedOnSpawn,
          "Edit-Mode audio.sync(allowPlayOnStart=false) does not auto-fire playOnStart");

    s.audio.setMusicVolume(0.35f);
    check(std::abs(s.audio.musicVolume() - 0.35f) < 1e-5f, "SceneAudio::setMusicVolume updates");
    s.audio.detach(0.f);

    // 6. AudioSettingsCommand Undo/Redo
    UndoStack undo;
    auto beforeAud = AudioSettingsSnapshot::capture(s.audio);
    s.audio.setReverb(ReverbPreset::Cave);
    s.audio.setBusVolume(AudioBus::Sfx, 0.4f);
    s.audio.setBusMuted(AudioBus::Ui, true);
    auto afterAud = AudioSettingsSnapshot::capture(s.audio);
    undo.pushAlreadyExecuted(
        std::make_unique<AudioSettingsCommand>("Edit Audio", beforeAud, afterAud));
    check(undo.undo(s) && s.audio.reverb() == ReverbPreset::None &&
              std::abs(s.audio.busVolume(AudioBus::Sfx) - 1.f) < 1e-4f &&
              !s.audio.busMuted(AudioBus::Ui),
          "AudioSettingsCommand undo restores reverb and bus states");
    check(undo.redo(s) && s.audio.reverb() == ReverbPreset::Cave &&
              std::abs(s.audio.busVolume(AudioBus::Sfx) - 0.4f) < 1e-4f &&
              s.audio.busMuted(AudioBus::Ui),
          "AudioSettingsCommand redo reapplies reverb and bus states");

    // 7. Headless render of all 4 Effects & Atmosphere sub-tabs
    EditorState state;
    EditorPanels panels;
    state.selectedId = fxEnt.id();
    state.dock.showBottom = true;
    state.bottomTab = 1; // EFFECTS
    UiContext ui;
    UiInput fi{};
    fi.windowWidth = 1440.f;
    fi.windowHeight = 900.f;
    for (int sub = 0; sub < 4; ++sub) {
        state.effectsSubTab = sub;
        HudCanvas fxCanvas;
        ui.beginFrame(fxCanvas, fi);
        panels.draw(ui, s, state, undo, edCam);
        ui.endFrame();
        check(!fxCanvas.items.empty(), "Effects sub-tab renders cleanly headlessly");
    }
}

void testMilestone4TerrainDebugAndUiDesigner() {
    auto tmpDir = std::filesystem::temp_directory_path() / "sos_m4_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // 1. Blank-Canvas TerrainAsset + binary .sosterrain round-trip
    EditorScene s;
    s.buildBlank();
    UndoStack undo;
    EditorState state;
    state.newTerrainSizeIdx = 0; // 64x64
    state.newTerrainCellSize = 1.0f;
    std::uint64_t tid = EditorPanels::createEntity(s, undo, state, CreateEntityKind::Terrain);
    Entity tEnt = s.find(tid);
    auto *tComp = tEnt ? tEnt.tryGet<TerrainComponent>() : nullptr;
    check(tEnt && tComp && tComp->asset && tComp->asset->valid(),
          "creates flat blank-canvas terrain entity");
    auto &ta = *tComp->asset;
    check(std::abs(ta.sampleHeight(0.0, 0.0)) < 1e-6, "blank terrain starts flat at y=0");

    // 2. Sculpt Raise + Dirty-Rect Undo/Redo + Paint + Hole + Foliage Scatter
    TerrainBrushTool brushTool;
    TerrainBrushSettings cfg{};
    cfg.enabled = true;
    cfg.mode = TerrainBrushMode::RaiseLower;
    cfg.radius = 5.0f;
    cfg.strength = 1.0f;
    check(brushTool.beginStroke(s, tid, cfg), "begins terrain sculpt stroke");
    for (int i = 0; i < 6; ++i)
        brushTool.applyStamp(s, tid, {0.0, 0.0, 0.0}, 0.05, false, cfg);
    brushTool.endStroke(s, undo);
    double sculptedY = ta.sampleHeight(0.0, 0.0);
    check(sculptedY > 0.5, "Raise brush elevates terrain height");
    check(undo.undo(s) && std::abs(ta.sampleHeight(0.0, 0.0)) < 1e-5,
          "TerrainStrokeCommand undo restores flat height");
    check(undo.redo(s) && std::abs(ta.sampleHeight(0.0, 0.0) - sculptedY) < 1e-4,
          "TerrainStrokeCommand redo reapplies sculpted height");

    cfg.mode = TerrainBrushMode::Paint;
    cfg.paintLayer = 2;
    brushTool.beginStroke(s, tid, cfg);
    brushTool.applyStamp(s, tid, {0.0, sculptedY, 0.0}, 0.05, false, cfg);
    brushTool.endStroke(s, undo);
    auto sp = ta.splatAt(ta.width / 2, ta.height / 2);
    check(sp[2] > 0 && (int(sp[0]) + int(sp[1]) + int(sp[2]) + int(sp[3])) == 255,
          "Paint brush writes normalized 4-layer RGBA8 splatmap");

    // Hole brush
    cfg.mode = TerrainBrushMode::Hole;
    cfg.radius = 2.0f;
    brushTool.beginStroke(s, tid, cfg);
    brushTool.applyStamp(s, tid, {10.0, 0.0, 10.0}, 0.05, false, cfg);
    brushTool.endStroke(s, undo);
    check(ta.isHoleAt(10.0, 10.0), "Hole brush punches clean terrain hole");

    // Binary .sosterrain save/load round-trip
    std::string binPath = AssetPaths::pathToUtf8(tmpDir / "world.sosterrain");
    check(ta.saveBinary(binPath), "saves .sosterrain binary");
    TerrainAsset reloaded;
    check(reloaded.loadBinary(binPath), "loads .sosterrain binary");
    check(reloaded.width == ta.width &&
              std::abs(reloaded.sampleHeight(0.0, 0.0) - sculptedY) < 1e-4 &&
              reloaded.isHoleAt(10.0, 10.0),
          ".sosterrain preserves heights and hole mask");

    // Foliage scatter into InstancedMeshComponent + Water plane
    cfg.mode = TerrainBrushMode::FoliageScatter;
    cfg.radius = 8.0f;
    brushTool.applyStamp(s, tid, {-8.0, 0.0, -8.0}, 0.05, false, cfg);
    Entity fol;
    for (const auto &ep : s.entities())
        if (ep.name() == "Terrain Foliage" && ep.has<InstancedMeshComponent>())
            fol = ep;
    check(fol && !fol.get<InstancedMeshComponent>().instances.empty(),
          "Foliage scatter populates GPU-instanced InstancedMeshComponent");
    std::uint64_t watId = TerrainBrushTool::spawnWaterPlane(s, undo, state, 0.25f, 64.f);
    check(s.find(watId) && s.find(watId).has<MeshComponent>() &&
              s.find(watId).get<MeshComponent>().material->planarReflection,
          "spawnWaterPlane creates planar-reflective water plane");

    // 3. Live Physics collision + Raycast + Slope/Hole-aware NavGrid on authored terrain
    auto rayHit = s.physics->raycast(s, Ray{{0.0, 20.0, 0.0}, {0.0, -1.0, 0.0}}, 50.0);
    check(rayHit && rayHit->entity == tEnt.id() && std::abs(rayHit->point.y - sculptedY) < 0.05,
          "JoltWorld::raycast hits authored TerrainComponent accurately");

    Entity ball = s.spawn("TestBall", {0.0, sculptedY + 1.2, 0.0});
    ball.emplace<ColliderComponent>(Shape::Sphere, Vec3{}, 0.5);
    ball.emplace<RigidBodyComponent>();
    GameInput emptyIn{};
    for (int f = 0; f < 90; ++f)
        s.tick(1.0 / 60.0, emptyIn);
    check(ball.transform().position.y >= sculptedY + 0.35 &&
              ball.transform().position.y <= sculptedY + 0.85,
          "Dynamic RigidBody collides and rests on sculpted authored terrain");

    auto nav = NavMesh::bakeFromScene(s);
    check(nav && nav->valid(), "Recast/Detour NavMesh bakes cleanly from sculpted terrain");
    auto nPath = nav->findPath({-12.0, 0.0, -12.0}, {12.0, 0.0, -12.0});
    check(!nPath.empty(), "Recast/Detour NavMesh finds 3D straight path across terrain");
    DebugDraw navDbg;
    nav->emitDebug(navDbg);
    check(!navDbg.depthLines.empty(), "NavMesh::emitDebug emits 3D polygon wireframe lines");

    // 4. 3D DebugVisualizer wireframes
    DebugDraw dbg;
    DebugOverlayFlags flags{true, true, true, true, true, true};
    DebugVisualizer::emit(dbg, s, state, flags, nav.get());
    check(!dbg.depthLines.empty(), "DebugVisualizer emits 3D collider/frustum/nav wireframes");

    // 5. UiDocument interactive mode serialization fix + resetState() + M4 EditorPanels render
    UiDocument doc;
    UiNode stretchP;
    stretchP.type = UiNodeType::Panel;
    stretchP.id = "root_stretch";
    stretchP.anchor = UiAnchor::Stretch;
    stretchP.panelMode = UiPanelMode::Interactive;
    doc.nodes.push_back(stretchP);
    std::string uiJson = doc.serialize();
    check(uiJson.find("\"mode\": \"interactive\"") != std::string::npos,
          "UiDocument::serialize emits explicit interactive mode for panels");
    auto parsedUi = UiDocument::parse(uiJson);
    check(parsedUi && parsedUi.document->nodes.size() == 1 &&
              parsedUi.document->nodes[0].panelMode == UiPanelMode::Interactive,
          "UiDocument round-trips interactive untitled Stretch panel");
    parsedUi.document->resetState();

    EditorCamera edCam;
    EditorPanels panels;
    UiContext ui;
    UiInput fi{};
    fi.windowWidth = 1440.f;
    fi.windowHeight = 900.f;
    state.dock.showBottom = true;
    state.bottomTab = 2; // TERRAIN
    HudCanvas tCanvas;
    ui.beginFrame(tCanvas, fi);
    panels.draw(ui, s, state, undo, edCam, nullptr, nullptr, nullptr, &cfg);
    ui.endFrame();
    check(!tCanvas.items.empty(), "M4 Terrain Editor tab renders cleanly headlessly");

    state.bottomTab = 3; // UI DESIGNER
    HudCanvas uCanvas;
    ui.beginFrame(uCanvas, fi);
    panels.draw(ui, s, state, undo, edCam, nullptr, nullptr, nullptr, &cfg);
    ui.endFrame();
    check(!uCanvas.items.empty() && state.uiDoc != nullptr,
          "M4 Visual UI Designer tab renders cleanly headlessly");

    std::filesystem::remove_all(tmpDir, ec);
}

void testMilestone5ScriptingRuntimeAndExport() {
    auto tmpDir = std::filesystem::temp_directory_path() / "sos_m5_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // 1. BehaviorRegistry custom C++ behavior + Scene::requestScene / requestQuit
    bool customRan = false;
    struct CustomProbeBehavior : public Behavior {
        bool *flag = nullptr;
        double boost = 0.0;
        CustomProbeBehavior(bool *f, double b) : flag(f), boost(b) {}
        void onStart() override {
            if (flag)
                *flag = true;
            entity().transform().position.x += float(boost);
        }
    };
    BehaviorRegistry::global().registerBehavior(
        "M5TestProbe", [&customRan](const BehaviorRegistry::PropertyMap &props) {
            double b = props.count("boost") ? std::stod(props.at("boost")) : 0.0;
            return std::make_unique<CustomProbeBehavior>(&customRan, b);
        });
    check(BehaviorRegistry::global().has("M5TestProbe"), "BehaviorRegistry registers custom C++ behavior");

    // 2. ScriptComponent rules + SceneSerializer round-trip + execution
    EditorScene s;
    s.buildBlank();
    Entity actor = s.spawn("ScriptedCube", {1.0, 2.0, 0.0});
    actor.emplace<PointLightComponent>(Vec3{1, 1, 1}, 2.5f, 10.f);
    ScriptComponent sc;
    sc.behaviorId = "M5TestProbe";
    sc.properties["boost"] = "3.5";
    ScriptRule rRot;
    rRot.trigger = ScriptTrigger::OnUpdate;
    rRot.action = ScriptAction::Rotate;
    rRot.vecParam = {0.0, 2.0, 0.0};
    sc.rules.push_back(rRot);
    ScriptRule rKey;
    rKey.trigger = ScriptTrigger::OnKeyPressed;
    rKey.action = ScriptAction::LoadScene;
    rKey.keyName = "Space";
    rKey.stringParam = "Level2";
    sc.rules.push_back(rKey);
    ScriptRule rLight;
    rLight.trigger = ScriptTrigger::OnStart;
    rLight.action = ScriptAction::ToggleLight;
    sc.rules.push_back(rLight);
    actor.emplace<ScriptComponent>(std::move(sc));

    std::string json = SceneSerializer::serialize(s);
    EditorScene s2;
    auto loadRes = SceneSerializer::deserialize(json, s2, true, true);
    check(loadRes.ok, "SceneSerializer round-trips ScriptComponent");
    Entity a2 = s2.findByName("ScriptedCube");
    const auto *a2Sc = a2 ? a2.tryGet<ScriptComponent>() : nullptr;
    check(a2 && a2Sc && a2Sc->behaviorId == "M5TestProbe" &&
              a2Sc->properties.at("boost") == "3.5" && a2Sc->rules.size() == 3,
          "Deserialized ScriptComponent preserves behaviorId, properties, and rules");

    GameInput gi{};
    s2.tick(0.1, gi);
    check(customRan && std::abs(a2.transform().position.x - 4.5) < 1e-4,
          "Custom registered behavior runs onStart and reads property bag");
    const auto *a2Pl = a2.tryGet<PointLightComponent>();
    check(a2Pl && std::abs(a2Pl->intensity) < 1e-4f,
          "ScriptBehavior OnStart ToggleLight rule executes cleanly");
    check(std::abs(a2.transform().rotation.y - 0.2) < 1e-4,
          "ScriptBehavior OnUpdate Rotate rule executes cleanly");

    gi.jump = true; // Space
    s2.tick(0.05, gi);
    auto reqSc = s2.takeRequestedScene();
    check(reqSc && *reqSc == "Level2",
          "ScriptBehavior OnKeyPressed LoadScene triggers Scene::requestScene");
    s2.requestQuit();
    check(s2.takeRequestedQuit() && !s2.takeRequestedQuit(),
          "Scene::requestQuit / takeRequestedQuit round-trips and resets");

    // 3. ProjectExporter StandaloneApp & CppCMakeProject + GameManifest + DataDrivenScene
    ProjectWorkspace ws;
    check(ws.createProject(AssetPaths::pathToUtf8(tmpDir / "MyProj"), "TestArcade"),
          "Create workspace for M5 export");
    SceneSerializer::saveFile(ws.resolveUtf8("Scenes/Main.sos.json"), s, ws.rootDir());

    // Create a dummy runtime binary to test copy & rename in headless unit test
    auto fakeRt = tmpDir / "FakeSosRuntime.bin";
    {
        std::ofstream f(fakeRt, std::ios::binary);
        f << "SOSRT";
    }

    ExportOptions stOpt;
    stOpt.mode = ExportMode::StandaloneApp;
    stOpt.gameTitle = "Test Arcade";
    stOpt.startupScene = "Scenes/Main.sos.json";
    stOpt.outputDir = AssetPaths::pathToUtf8(tmpDir / "dist_app");
    stOpt.runtimeBinaryPath = AssetPaths::pathToUtf8(fakeRt);
    stOpt.requireRuntimeBinary = true;
    auto stRes = ProjectExporter::exportGame(ws, stOpt, &s, "Scenes/Main.sos.json");
    check(stRes.ok && !stRes.executablePath.empty() &&
              std::filesystem::exists(AssetPaths::utf8ToPath(stRes.executablePath)) &&
              std::filesystem::exists(AssetPaths::utf8ToPath(stRes.manifestPath)),
          "ProjectExporter StandaloneApp packages runtime binary, manifest, and scenes");

    auto mLoaded = loadGameManifest(AssetPaths::utf8ToPath(stRes.manifestPath));
    check(mLoaded.ok && mLoaded.manifest.title == "Test Arcade" &&
              !mLoaded.manifest.scenes.empty() && !mLoaded.manifest.enableHostHotkeys,
          "GameManifest round-trips exported game.sos.json");

    DataDrivenScene dds(mLoaded.manifest.startupScene, stRes.outputPath);
    dds.build();
    check(dds.isLoaded() && bool(dds.findByName("ScriptedCube")),
          "DataDrivenScene boots exported scene headlessly");

    std::filesystem::create_directories(AssetPaths::utf8ToPath(ws.rootDir()) / "Scripts", ec);
    {
        std::ofstream sf(AssetPaths::utf8ToPath(ws.rootDir()) / "Scripts" / "AutoSpin.hpp",
                         std::ios::binary);
        sf << "#pragma once\n";
    }
    ExportOptions cppOpt = stOpt;
    cppOpt.mode = ExportMode::CppCMakeProject;
    cppOpt.outputDir = AssetPaths::pathToUtf8(tmpDir / "dist_cpp");
    auto cppRes = ProjectExporter::exportGame(ws, cppOpt, &s, "Scenes/Main.sos.json");
    check(cppRes.ok &&
              std::filesystem::exists(AssetPaths::utf8ToPath(cppRes.outputPath) / "CMakeLists.txt") &&
              std::filesystem::exists(AssetPaths::utf8ToPath(cppRes.outputPath) / "src" / "main.cpp") &&
              std::filesystem::exists(AssetPaths::utf8ToPath(cppRes.outputPath) / "src" / "CustomBehaviors.hpp") &&
              std::filesystem::exists(AssetPaths::utf8ToPath(cppRes.outputPath) / "Scripts" / "AutoSpin.hpp"),
          "ProjectExporter CppCMakeProject generates CMakeLists.txt, main.cpp, CustomBehaviors.hpp, and Scripts/");

    std::filesystem::remove_all(tmpDir, ec);
}

void testPhase4StudioV2PresetsAndRoboto() {
    EditorScene s;
    s.buildDefault();
    check(s.lighting.post.toneMap == ToneMap::AgX,
          "Phase4 EditorScene defaults to Filament AgX tone mapping");

    EditorState::applyLookPreset(s.lighting, 1); // Fall Guys (Stylized)
    check(s.lighting.post.saturation > 1.1f && s.lighting.post.vibrance > 1.1f,
          "Phase4 Fall Guys (Stylized) Look Preset applies vibrant grading");

    EditorState::applyLookPreset(s.lighting, 2); // Realistic (Cinema)
    check(s.lighting.post.ssrEnabled && s.lighting.post.vignetteEnabled && s.lighting.contactShadows,
          "Phase4 Realistic (Cinema) Look Preset enables SSR, Vignette, and Contact Shadows");

    EditorState state;
    state.shadingMode = ViewportShadingMode::MaterialPreview;
    auto robotoPath = AssetPaths::resourceRoot() / "assets" / "fonts" / "Roboto-Regular.ttf";
    if (std::filesystem::exists(robotoPath)) {
        auto f = FontLoader::load(robotoPath, 14.f);
        check(bool(f) && f.value != nullptr, "Phase4 loads Roboto-Regular.ttf cleanly");
        state.uiFont = f.value;
        check(state.resolvedTheme().font == state.uiFont,
              "Phase4 EditorState::resolvedTheme() injects Roboto uiFont");
    }

    EditorCamera edCam;
    UndoStack undo;
    EditorPanels panels;
    UiContext ui;
    UiInput fi{};
    fi.windowWidth = 1440.f;
    fi.windowHeight = 900.f;
    state.dock.showBottom = true;
    state.bottomTab = 4; // CONSOLE
    state.log("Phase 4 Console check", EditorState::LogEntry::Level::Info);
    HudCanvas cCanvas;
    ui.beginFrame(cCanvas, fi);
    panels.draw(ui, s, state, undo, edCam, nullptr, nullptr, nullptr, nullptr);
    ui.endFrame();
    check(!cCanvas.items.empty(), "Phase4 Console & Shading chrome render cleanly headlessly");
}

struct Phase6AutoProbe final : public sos::Behavior {
    float val = 0.f;
    explicit Phase6AutoProbe(const sos::BehaviorRegistry::PropertyMap &p) {
        val = sos::PropertyBag{&p}.getFloat("val", 1.f);
    }
};
SOS_REGISTER_BEHAVIOR("Phase6AutoProbe", Phase6AutoProbe);

void testPhase6PureCppScripting() {
    BehaviorRegistry::PropertyMap p{
        {"f", "2.5"}, {"i", "42"}, {"b", "true"}, {"s", "hello"}, {"v", "1, 2.5, -3"}};
    PropertyBag bag{&p};
    check(std::abs(bag.getFloat("f") - 2.5f) < 1e-5f && bag.getInt("i") == 42 &&
              bag.getBool("b") && bag.getString("s") == "hello" &&
              length(bag.getVec3("v") - Vec3{1.f, 2.5f, -3.f}) < 1e-5f,
          "Phase6 PropertyBag parses float, int, bool, string, and Vec3");

    check(BehaviorRegistry::global().has("CharacterMover") &&
              BehaviorRegistry::global().has("PatrolAgent") &&
              BehaviorRegistry::global().has("Phase6AutoProbe"),
          "Phase6 built-in CharacterMover/PatrolAgent and SOS_REGISTER_BEHAVIOR register cleanly");
}

void testWaveA1StudioAndUiRegressions() {
    // 1. B10: Slider format-string security (UiContext + UiDocument)
    {
        UiContext ui;
        UiInput in{};
        in.windowWidth = 640.f;
        in.windowHeight = 480.f;

        auto drawSliderText = [&](const char *fmt, float val) -> std::string {
            HudCanvas c;
            ui.beginFrame(c, in);
            ui.beginPanel("fmt_p", 10.f, 10.f, 300.f, 120.f);
            float v = val;
            ui.slider("Val", v, 0.f, 100.f, fmt);
            ui.endPanel();
            ui.endFrame();
            std::string found;
            for (const auto &it : c.items) {
                if (it.kind == HudItemKind::Text && it.label != "Val")
                    found = it.label;
            }
            return found;
        };

        check(drawSliderText("%.1f%%", 12.34f) == "12.3%",
              "Slider safely formats %.1f%% with literal percent suffix");
        check(drawSliderText("%.2f m", 3.5f) == "3.50 m",
              "Slider safely formats %.2f m with literal suffix");
        check(drawSliderText("%p", 1.5f) == "1.50",
              "Slider rejects unsafe %p format specifier and falls back to %.2f");
        check(drawSliderText("%s%s%n%x", 1.5f) == "1.50",
              "Slider rejects malicious %s%s%n%x format string and falls back to %.2f");

        auto parsed = UiDocument::parse(R"({
            "nodes": [
                { "type": "panel", "id": "p", "w": 300, "h": 140, "children": [
                    { "type": "slider", "id": "s_bad", "label": "Bad", "value": 2.5, "min": 0, "max": 10, "format": "%s%s%n%x" },
                    { "type": "slider", "id": "s_ok", "label": "Ok", "value": 12.34, "min": 0, "max": 100, "format": "%.1f%%" }
                ]}
            ]
        })");
        check(parsed && parsed.document != nullptr, "UiDocument parses slider test JSON");
        HudCanvas docCanvas;
        ui.beginFrame(docCanvas, in);
        parsed.document->draw(ui);
        ui.endFrame();
        bool sawSafeFallback = false;
        bool sawPct = false;
        for (const auto &it : docCanvas.items) {
            if (it.kind == HudItemKind::Text) {
                if (it.label == "2.50")
                    sawSafeFallback = true;
                if (it.label == "12.3%")
                    sawPct = true;
            }
        }
        check(sawSafeFallback && sawPct,
              "UiDocument slider validates format string and falls back safely");
    }

    // 2. AssetPaths::resolveWithin trailing-slash safety & traversal rejection
    {
        auto tmpDir = std::filesystem::temp_directory_path() / "sos_a1_assetpaths_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir / "sub", ec);

        std::string baseTrailing = AssetPaths::pathToUtf8(tmpDir) + "/";
        auto dotRes = AssetPaths::resolveWithin(AssetPaths::utf8ToPath(baseTrailing), ".");
        check(dotRes.has_value(),
              "resolveWithin handles trailing slash on existing baseDir when rel is '.'");
        auto subRes = AssetPaths::resolveWithin(AssetPaths::utf8ToPath(baseTrailing), "sub/tex.png");
        check(subRes.has_value(),
              "resolveWithin handles trailing slash on existing baseDir for relative child");

        std::string missingTrailing = AssetPaths::pathToUtf8(tmpDir / "missing_base") + "/";
        auto missDot = AssetPaths::resolveWithin(AssetPaths::utf8ToPath(missingTrailing), ".");
        check(missDot.has_value(),
              "resolveWithin handles trailing slash on non-existent baseDir safely");

        check(!AssetPaths::resolveWithin(tmpDir, "../escape.png").has_value(),
              "resolveWithin rejects parent traversal");
        check(!AssetPaths::resolveWithin(tmpDir, "/etc/passwd").has_value(),
              "resolveWithin rejects absolute path");
        check(!AssetPaths::resolveWithin(tmpDir, "%2e%2e/escape.png", true).has_value(),
              "resolveWithin rejects URI-encoded traversal");
        check(!AssetPaths::resolveWithin(tmpDir, "C:\\foo.png").has_value(),
              "resolveWithin rejects drive-prefixed path");

        std::filesystem::remove_all(tmpDir, ec);
    }

    // 3. B12: RigidBody mass + inverseMass + MotionType::Kinematic in Inspector
    {
        EditorScene s;
        s.buildBlank();
        Entity bodyEnt = s.spawn("BodyEnt", {0, 2, 0});
        auto &rb = bodyEnt.emplace<RigidBodyComponent>();
        rb.motion = MotionType::Dynamic;
        rb.mass = 2.0f;
        rb.inverseMass = 0.5;

        EditorState state;
        state.selectedId = bodyEnt.id();
        UndoStack undo;
        EditorCamera cam;
        EditorPanels panels;
        UiContext ui;

        auto textCenter = [](const HudCanvas::Item &t) -> Vec2 {
            float tw = HudCanvas::measureTextWidth(t.label, t.scale, t.font);
            float th = HudCanvas::measureTextHeight(t.scale, t.font);
            return {t.x + tw * 0.5f, t.y + th * 0.5f};
        };

        auto findItemRightOfLabel = [&](const HudCanvas &c, std::string_view lbl,
                                        HudItemKind kind) -> UiRect {
            for (const auto &t : c.items) {
                if (t.kind == HudItemKind::Text && t.label == lbl) {
                    Vec2 tc = textCenter(t);
                    for (const auto &r : c.items) {
                        if (r.kind == kind && r.x > t.x &&
                            std::abs((r.y + r.h * 0.5f) - tc.y) < 14.f) {
                            return {r.x, r.y, r.w, r.h};
                        }
                    }
                }
            }
            return {};
        };

        UiInput in{};
        in.windowWidth = 1440.f;
        in.windowHeight = 900.f;
        HudCanvas c1;
        ui.beginFrame(c1, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        // Check Motion Type dropdown exists and Mass field exists
        bool hasMotionLabel = false;
        for (const auto &it : c1.items) {
            if (it.kind == HudItemKind::Text && it.label == "Motion Type")
                hasMotionLabel = true;
        }
        check(hasMotionLabel, "RigidBody inspector exposes Motion Type dropdown");

        UiRect massRect = findItemRightOfLabel(c1, "Mass", HudItemKind::RoundedRect);
        check(massRect.w > 1.f, "RigidBody inspector renders Mass dragFloat");

        // Drag Mass field to change mass -> both rb.mass and rb.inverseMass must sync
        UiInput dragIn = in;
        dragIn.mouseX = massRect.x + massRect.w * 0.5f;
        dragIn.mouseY = massRect.y + massRect.h * 0.5f;
        dragIn.mouseDown = true;
        dragIn.mousePressed = true;
        HudCanvas c2;
        ui.beginFrame(c2, dragIn);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        dragIn.mousePressed = false;
        dragIn.mouseX += 25.f;
        HudCanvas c3;
        ui.beginFrame(c3, dragIn);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        dragIn.mouseDown = false;
        dragIn.mouseReleased = true;
        HudCanvas c4;
        ui.beginFrame(c4, dragIn);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        check(rb.mass > 2.5f && std::abs(rb.inverseMass - (1.0 / double(rb.mass))) < 1e-6,
              "Editing RigidBody Mass updates rb.mass and keeps rb.inverseMass synchronized");

        // Switch Motion Type to Kinematic via dropdown
        UiRect motionRect = findItemRightOfLabel(c1, "Motion Type", HudItemKind::RoundedRect);
        check(motionRect.w > 1.f, "Motion Type dropdown rect located");
        UiInput clickDrop = in;
        clickDrop.mouseX = motionRect.x + motionRect.w * 0.5f;
        clickDrop.mouseY = motionRect.y + motionRect.h * 0.5f;
        clickDrop.mouseDown = true;
        clickDrop.mousePressed = true;
        HudCanvas cDrop1;
        ui.beginFrame(cDrop1, clickDrop);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        clickDrop.mouseDown = false;
        clickDrop.mousePressed = false;
        clickDrop.mouseReleased = true;
        HudCanvas cDrop2;
        ui.beginFrame(cDrop2, clickDrop);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        // Find "Kinematic" popup item in overlayLayers
        Vec2 kinCenter{};
        bool foundKin = false;
        for (const auto &[layer, vec] : cDrop2.overlayLayers) {
            (void)layer;
            for (const auto &it : vec) {
                if (it.kind == HudItemKind::Text && it.label == "Kinematic") {
                    kinCenter = textCenter(it);
                    foundKin = true;
                }
            }
        }
        check(foundKin, "Motion Type dropdown lists Kinematic option");

        UiInput pickKin = in;
        pickKin.mouseX = kinCenter.x;
        pickKin.mouseY = kinCenter.y;
        pickKin.mouseDown = true;
        pickKin.mousePressed = true;
        HudCanvas cDrop3;
        ui.beginFrame(cDrop3, pickKin);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        pickKin.mouseDown = false;
        pickKin.mousePressed = false;
        pickKin.mouseReleased = true;
        HudCanvas cDrop4;
        ui.beginFrame(cDrop4, pickKin);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        check(rb.motion == MotionType::Kinematic && rb.inverseMass == 0.0,
              "Switching MotionType to Kinematic updates rb.motion and sets inverseMass=0");
    }

    // 4. Transform Inspector quaternion preservation & display when unedited
    {
        EditorScene s;
        s.buildBlank();
        Entity qEnt = s.spawn("QuatNode", {0, 0, 0});
        Quat q = glm::angleAxis(0.8f, glm::normalize(Vec3{0.2f, 0.9f, 0.4f}));
        qEnt.transform().orientation = q;
        qEnt.transform().rotation = {0.f, 0.f, 0.f};

        EditorState state;
        state.selectedId = qEnt.id();
        UndoStack undo;
        EditorCamera cam;
        EditorPanels panels;
        UiContext ui;
        UiInput in{};
        in.windowWidth = 1440.f;
        in.windowHeight = 900.f;

        HudCanvas c;
        for (int i = 0; i < 3; ++i) {
            c = HudCanvas{};
            ui.beginFrame(c, in);
            panels.draw(ui, s, state, undo, cam);
            ui.endFrame();
        }
        check(qEnt.transform().orientation.has_value() &&
                  std::abs(qEnt.transform().orientation->w - q.w) < 1e-6f &&
                  std::abs(qEnt.transform().orientation->x - q.x) < 1e-6f &&
                  std::abs(qEnt.transform().orientation->y - q.y) < 1e-6f &&
                  std::abs(qEnt.transform().orientation->z - q.z) < 1e-6f,
              "Transform inspector preserves tr.orientation on idle frames");
        check(length(qEnt.transform().rotation) < 1e-6f,
              "Transform inspector does not overwrite tr.rotation when unedited");

        Vec3 expDeg = quatToEuler(q) * float(180.0 / pi);
        char expX[32]{};
        std::snprintf(expX, sizeof(expX), "%.2f", double(expDeg.x));
        bool sawQuatEulerX = false;
        for (const auto &it : c.items) {
            if (it.kind == HudItemKind::Text && it.label == expX)
                sawQuatEulerX = true;
        }
        check(sawQuatEulerX,
              "Transform inspector displays Euler degrees derived from tr.orientation");
    }

    // 5. Rename Entity Undo/Redo correctness + Scene checkbox Undo + View->Wireframe
    {
        EditorScene s;
        s.buildBlank();
        Entity ent = s.spawn("Alpha", {0, 0, 0});
        EditorState state;
        state.selectedId = ent.id();
        UndoStack undo;
        EditorCamera cam;
        EditorPanels panels;
        UiContext ui;
        UiInput in{};
        in.windowWidth = 1440.f;
        in.windowHeight = 900.f;

        auto textCenter = [](const HudCanvas::Item &t) -> Vec2 {
            float tw = HudCanvas::measureTextWidth(t.label, t.scale, t.font);
            float th = HudCanvas::measureTextHeight(t.scale, t.font);
            return {t.x + tw * 0.5f, t.y + th * 0.5f};
        };

        HudCanvas c1;
        ui.beginFrame(c1, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        UiRect nameField{};
        for (const auto &t : c1.items) {
            if (t.kind == HudItemKind::Text && t.label == "Name") {
                Vec2 tc = textCenter(t);
                for (const auto &r : c1.items) {
                    if (r.kind == HudItemKind::RoundedRect && r.x > t.x &&
                        std::abs((r.y + r.h * 0.5f) - tc.y) < 14.f) {
                        nameField = {r.x, r.y, r.w, r.h};
                        break;
                    }
                }
            }
        }
        check(nameField.w > 1.f, "Located Name textInput rect in Inspector");

        // Click to focus
        UiInput f1 = in;
        f1.mouseX = nameField.x + nameField.w * 0.5f;
        f1.mouseY = nameField.y + nameField.h * 0.5f;
        f1.mouseDown = true;
        f1.mousePressed = true;
        HudCanvas c2;
        ui.beginFrame(c2, f1);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        // Type "2" -> "Alpha2"
        UiInput f2 = in;
        f2.textEntered = "2";
        HudCanvas c3;
        ui.beginFrame(c3, f2);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        // Commit with Enter
        UiInput f3 = in;
        f3.keyEnter = true;
        HudCanvas c4;
        ui.beginFrame(c4, f3);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        check(ent.name() == "Alpha2", "Rename Entity updates entity name to Alpha2");
        check(undo.canUndo(), "Rename Entity pushes an Undo command");
        check(undo.undo(s) && ent.name() == "Alpha",
              "Undo restores entity name back to Alpha");
        check(undo.redo(s) && ent.name() == "Alpha2",
              "Redo restores entity name back to Alpha2");

        // Scene Settings Shadows checkbox Undo
        state.selectedId = 0;
        undo.clear();
        bool origShadows = s.lighting.shadows;
        HudCanvas sc1;
        ui.beginFrame(sc1, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        Vec2 shPos{};
        bool foundShadows = false;
        for (const auto &t : sc1.items) {
            if (t.kind == HudItemKind::Text && t.label == "Shadows") {
                shPos = textCenter(t);
                foundShadows = true;
                break;
            }
        }
        check(foundShadows, "Located Shadows checkbox in Scene Inspector");
        UiInput shClick = in;
        shClick.mouseX = shPos.x;
        shClick.mouseY = shPos.y;
        shClick.mouseDown = true;
        shClick.mousePressed = true;
        HudCanvas sc2;
        ui.beginFrame(sc2, shClick);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        shClick.mouseDown = false;
        shClick.mousePressed = false;
        shClick.mouseReleased = true;
        HudCanvas sc3;
        ui.beginFrame(sc3, shClick);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        check(s.lighting.shadows != origShadows && undo.canUndo(),
              "Scene Shadows checkbox toggles lighting and pushes Undo command");
        check(undo.undo(s) && s.lighting.shadows == origShadows,
              "Undo restores Scene Shadows state");

        // View -> Wireframe toggles ViewportShadingMode::Wireframe
        Vec2 viewPos{};
        bool foundView = false;
        for (const auto &it : sc1.items) {
            if (it.kind == HudItemKind::Text && it.label == "View") {
                viewPos = textCenter(it);
                foundView = true;
                break;
            }
        }
        check(foundView, "Located View menu item");
        UiInput openView = in;
        openView.mouseX = viewPos.x;
        openView.mouseY = viewPos.y;
        openView.mouseDown = true;
        openView.mousePressed = true;
        HudCanvas vm1;
        ui.beginFrame(vm1, openView);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        openView.mouseDown = false;
        openView.mousePressed = false;
        openView.mouseReleased = true;
        HudCanvas vm2;
        ui.beginFrame(vm2, openView);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        Vec2 wirePos{};
        bool foundWire = false;
        for (const auto &[layer, vec] : vm2.overlayLayers) {
            (void)layer;
            for (const auto &it : vec) {
                if (it.kind == HudItemKind::Text && it.label == "Wireframe") {
                    wirePos = textCenter(it);
                    foundWire = true;
                }
            }
        }
        check(foundWire, "View menu lists Wireframe option");
        UiInput pickWire = in;
        pickWire.mouseX = wirePos.x;
        pickWire.mouseY = wirePos.y;
        pickWire.mouseDown = true;
        pickWire.mousePressed = true;
        HudCanvas vm3;
        ui.beginFrame(vm3, pickWire);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        pickWire.mouseDown = false;
        pickWire.mousePressed = false;
        pickWire.mouseReleased = true;
        HudCanvas vm4;
        ui.beginFrame(vm4, pickWire);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        check(state.wireframe && state.shadingMode == ViewportShadingMode::Wireframe,
              "View -> Wireframe toggles shadingMode to Wireframe");
    }
}

void testWaveB1bStudioAndUi() {
    auto textCenter = [](const HudCanvas::Item &t) -> Vec2 {
        float tw = HudCanvas::measureTextWidth(t.label, t.scale, t.font);
        float th = HudCanvas::measureTextHeight(t.scale, t.font);
        return {t.x + tw * 0.5f, t.y + th * 0.5f};
    };

    // 1. glTF AssetActions::spawnModelAsset -> GltfModelComponent + Undo + ViewportPicker
    {
        auto tmpRoot = std::filesystem::temp_directory_path() / "sos_b1b_gltf_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);

        ProjectWorkspace ws;
        check(ws.createProject(AssetPaths::pathToUtf8(tmpRoot), "GltfProj"), "create glTF proj");
        {
            std::ofstream gltf(tmpRoot / "Assets" / "Models" / "hero.gltf", std::ios::binary);
            gltf << R"({"asset":{"version":"2.0"}})";
        }

        EditorScene s;
        s.buildBlank();
        UndoStack undo;
        EditorState state;
        AssetCache cache;

        std::uint64_t gid = AssetActions::spawnModelAsset(
            s, undo, state, ws, cache, "Assets/Models/hero.gltf", {0.0, 0.0, 0.0});
        Entity ge = s.find(gid);
        check(gid != 0 && ge && ge.has<GltfModelComponent>() && !ge.has<SkinnedMeshComponent>(),
              "spawnModelAsset(.gltf) creates entity with GltfModelComponent (no SkinnedMeshComponent)");
        check(ge.get<GltfModelComponent>().path == "Assets/Models/hero.gltf" &&
                  ge.get<GltfModelComponent>().playing && ge.get<GltfModelComponent>().loop,
              "GltfModelComponent initialized with relative path, playing=true, loop=true");

        EditorCamera cam;
        cam.focusPoint({0, 0, 0}, 4.0);
        FrameSize vp = FrameSize::make({800, 600}, {800, 600}, 1.f);
        ViewportPicker picker;
        auto sp = cam.worldToScreen({0, 0, 0}, vp);
        auto pickGltf = picker.pick(s, cam, sp.x, sp.y, vp);
        check(pickGltf.entityId == gid && !pickGltf.isIcon,
              "ViewportPicker ray-picks GltfModelComponent entity accurately");

        check(undo.undo(s) && !s.find(gid), "Undo removes spawned glTF entity");
        check(undo.redo(s) && s.find(gid) && s.find(gid).has<GltfModelComponent>(),
              "Redo restores spawned glTF entity");

        // CharacterControllerComponent & TerrainComponent picking
        Entity ccEnt = s.spawn("CharCtrl", {3.0, 0.0, 0.0});
        ccEnt.emplace<CharacterControllerComponent>();
        auto spCc = cam.worldToScreen({3.0, 0.9, 0.0}, vp);
        auto pickCc = picker.pick(s, cam, spCc.x, spCc.y, vp);
        check(pickCc.entityId == ccEnt.id() && !pickCc.isIcon,
              "ViewportPicker picks CharacterControllerComponent entity");

        Entity terEnt = s.spawn("FlatTerr", {0.0, 0.0, 0.0});
        {
            TerrainComponent tc;
            tc.asset = TerrainAsset::createFlat(64, 1.0f);
            terEnt.emplace<TerrainComponent>(std::move(tc));
        }
        auto spTer = cam.worldToScreen({-10.0, 0.0, -10.0}, vp);
        auto pickTer = picker.pick(s, cam, spTer.x, spTer.y, vp);
        check(pickTer.entityId == terEnt.id() && !pickTer.isIcon,
              "ViewportPicker picks TerrainComponent away from origin");

        std::filesystem::remove_all(tmpRoot, ec);
    }

    // 2. GizmoController CCW +Y rotation & World-space Scale
    {
        EditorScene s;
        s.buildBlank();
        EditorState state;
        EditorCamera cam;
        cam.focusPoint({0, 0, 0}, 5.0);
        FrameSize vp = FrameSize::make({800, 600}, {800, 600}, 1.f);

        Entity target = s.spawn("GizmoTarget", {0, 0, 0});
        state.selectedId = target.id();
        state.tool = GizmoTool::Rotate;
        state.space = GizmoSpace::World;

        GizmoController gizmo;
        double gs = std::clamp(length(Vec3{0, 0, 0} - cam.camera().position) * 0.16, 0.25, 25.0);
        double ringR = gs * 0.95;
        auto pStart = cam.worldToScreen(Vec3{-float(ringR * 0.7071), 0.0f, float(ringR * 0.7071)}, vp);
        auto pEnd = cam.worldToScreen(Vec3{float(ringR * 0.7071), 0.0f, float(ringR * 0.7071)}, vp);
        check(gizmo.beginDrag(s, state, cam, pStart.x, pStart.y, vp),
              "Gizmo Rotate hits Y ring unambiguously");
        check(gizmo.activeHandle() == GizmoHandle::AxisY, "Selected handle is AxisY");
        gizmo.updateDrag(s, state, cam, pEnd.x, pEnd.y, vp);
        auto rotDelta = gizmo.endDrag(s);
        check(rotDelta.has_value(), "Rotate drag produces delta");
        Vec3 fwdAfter = target.transform().forward();
        // Starting forward is (0, 0, -1). CCW +90 deg around +Y rotates (0, 0, -1) -> (-1, 0, 0)
        // and rotates (0, 0, +1) -> (+1, 0, 0).
        Vec3 zRotated = rotateVec(target.transform().localRotationQuat(), Vec3{0, 0, 1});
        check(zRotated.x > 0.7f && fwdAfter.x < -0.7f,
              "Gizmo Rotate Y uses canonical right-handed CCW +Y convention (+Z -> +X)");

        // World-space Scale on 90-deg Y-rotated entity
        Entity sclEnt = s.spawn("ScaleTarget", {0, 0, 0});
        sclEnt.transform().rotation = {0.f, float(pi * 0.5), 0.f};
        sclEnt.transform().orientation.reset();
        state.selectedId = sclEnt.id();
        state.tool = GizmoTool::Scale;
        state.space = GizmoSpace::World;

        double sGs = std::clamp(length(Vec3{0, 0, 0} - cam.camera().position) * 0.16, 0.25, 25.0);
        auto sStart = cam.worldToScreen(Vec3{float(sGs * 0.6), 0.0, 0.0}, vp);
        auto sEnd = cam.worldToScreen(Vec3{float(sGs * 0.6 + 1.0), 0.0, 0.0}, vp);
        check(gizmo.beginDrag(s, state, cam, sStart.x, sStart.y, vp),
              "Gizmo Scale hits World X shaft");
        gizmo.updateDrag(s, state, cam, sEnd.x, sEnd.y, vp);
        gizmo.endDrag(s);
        check(std::abs(sclEnt.transform().scale.x - 1.0f) < 1e-3f &&
                  sclEnt.transform().scale.z > 1.2f,
              "World-space Scale X on 90-deg Y-rotated entity scales local Z axis");
    }

    // 3. Terrain Foliage Scatter Undo/Redo + PIE NavMesh preservation
    {
        EditorScene s;
        s.buildBlank();
        UndoStack undo;
        EditorState state;

        Entity floorEnt = s.spawn("WalkFloor", {0, 0, 0});
        floorEnt.transform().scale = {20.0, 1.0, 20.0};
        {
            MeshComponent mc;
            mc.asset = PrimitiveFactory::createPlane();
            floorEnt.emplace<MeshComponent>(std::move(mc));
        }

        state.newTerrainSizeIdx = 0;
        std::uint64_t tid = EditorPanels::createEntity(s, undo, state, CreateEntityKind::Terrain);
        TerrainBrushTool tool;
        TerrainBrushSettings cfg{};
        cfg.enabled = true;
        cfg.mode = TerrainBrushMode::FoliageScatter;
        cfg.radius = 8.0f;
        cfg.strength = 1.0f;
        check(tool.beginStroke(s, tid, cfg), "begins FoliageScatter stroke");
        tool.applyStamp(s, tid, {0, 0, 0}, 0.05, false, cfg);
        tool.endStroke(s, undo);

        Entity fol;
        for (const auto &ep : s.entities())
            if (ep.name() == "Terrain Foliage" && ep.has<InstancedMeshComponent>())
                fol = ep;
        check(fol && !fol.get<InstancedMeshComponent>().instances.empty(),
              "FoliageScatter created foliage instances");
        const std::size_t folCount = fol.get<InstancedMeshComponent>().instances.size();
        check(undo.undo(s), "Undo FoliageScatter stroke succeeds");
        Entity folAfterUndo;
        for (const auto &ep : s.entities())
            if (ep.name() == "Terrain Foliage" && ep.has<InstancedMeshComponent>())
                folAfterUndo = ep;
        check(!folAfterUndo || folAfterUndo.get<InstancedMeshComponent>().instances.empty(),
              "Undo FoliageScatter removes scattered foliage");
        check(undo.redo(s), "Redo FoliageScatter succeeds");
        Entity folAfterRedo;
        for (const auto &ep : s.entities())
            if (ep.name() == "Terrain Foliage" && ep.has<InstancedMeshComponent>())
                folAfterRedo = ep;
        check(folAfterRedo &&
                  folAfterRedo.get<InstancedMeshComponent>().instances.size() == folCount,
              "Redo FoliageScatter restores exact instance count");

        // PIE NavMesh preservation
        s.navMesh = NavMesh::bakeFromScene(s);
        check(s.navMesh && s.navMesh->valid(), "NavMesh baked before PIE");
        PieController pie;
        check(pie.startPlay(s, state), "PIE starts with NavMesh");
        s.tick(1.0 / 60.0, {});
        check(pie.stopPlay(s, state), "PIE stops");
        check(s.navMesh && s.navMesh->valid(),
              "PieController::stopPlay preserves valid scene.navMesh across PIE");
    }

    // 4. v2 Components in Inspector & Dead Placebo Removal + TagComponent::active Undo
    {
        EditorScene s;
        s.buildBlank();
        Entity ent = s.spawn("V2Actor", {0, 0, 0});
        ent.emplace<GltfModelComponent>(GltfModelComponent{"Assets/Models/bot.glb", 0, true, true, 1.f, 0.f});
        ent.emplace<CharacterControllerComponent>();
        ent.emplace<NavAgentComponent>();
        ent.emplace<CameraComponent>();
        ent.emplace<SkyboxComponent>();
        {
            MeshComponent mc;
            mc.asset = PrimitiveFactory::createCube();
            auto mat = MaterialAsset::toon();
            mc.material = mat;
            ent.emplace<MeshComponent>(std::move(mc));
        }
        ScriptComponent sc;
        sc.behaviorId = "Spinner";
        sc.properties["speed"] = "2.5";
        ent.emplace<ScriptComponent>(std::move(sc));

        EditorState state;
        state.selectedId = ent.id();
        UndoStack undo;
        EditorCamera cam;
        EditorPanels panels;
        UiContext ui;
        UiInput in{};
        in.windowWidth = 1440.f;
        in.windowHeight = 1600.f;

        HudCanvas c;
        ui.beginFrame(c, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();

        auto hasText = [&](std::string_view lbl) {
            for (const auto &it : c.items)
                if (it.kind == HudItemKind::Text && it.label == lbl)
                    return true;
            return false;
        };
        check(hasText("Active") && hasText("glTF Model") && hasText("Character Controller") &&
                  hasText("NavAgent") && hasText("Camera") && hasText("Skybox (HDRI / IBL)") &&
                  hasText("Properties (PropertyBag)"),
              "Inspector exposes TagComponent::active and all v2 components");
        check(!hasText("Procedural Relief") && !hasText("Triplanar") &&
                  !hasText("Planar Water") && !hasText("Reflection Probe"),
              "Inspector removes dead v1 placebo controls");

        // Toggle TagComponent::active via checkbox -> Undo restores
        Vec2 actPos{};
        for (const auto &it : c.items) {
            if (it.kind == HudItemKind::Text && it.label == "Active") {
                actPos = textCenter(it);
                break;
            }
        }
        UiInput clk = in;
        clk.mouseX = actPos.x;
        clk.mouseY = actPos.y;
        clk.mouseDown = true;
        clk.mousePressed = true;
        HudCanvas c2;
        ui.beginFrame(c2, clk);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        clk.mouseDown = false;
        clk.mousePressed = false;
        clk.mouseReleased = true;
        HudCanvas c3;
        ui.beginFrame(c3, clk);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        check(!ent.active() && undo.canUndo(), "Active checkbox toggles entity inactive with Undo");
        check(undo.undo(s) && ent.active(), "Undo restores TagComponent::active=true");

        // Dead Atmosphere / Audio placebos removed
        state.dock.showBottom = true;
        state.bottomTab = 1;
        state.effectsSubTab = 0;
        HudCanvas cAtm;
        ui.beginFrame(cAtm, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        auto hasTextIn = [&](const HudCanvas &hc, std::string_view lbl) {
            for (const auto &it : hc.items)
                if (it.kind == HudItemKind::Text && it.label == lbl)
                    return true;
            return false;
        };
        check(!hasTextIn(cAtm, "Cloud Coverage") && !hasTextIn(cAtm, "Night Stars & Moon"),
              "Atmosphere tab removes dead Clouds/Stars placebos");
        state.effectsSubTab = 3;
        HudCanvas cAud;
        ui.beginFrame(cAud, in);
        panels.draw(ui, s, state, undo, cam);
        ui.endFrame();
        check(!hasTextIn(cAud, "Reverb Preset"), "Audio tab removes dead Reverb Preset placebo");
    }

    // 5. Hybrid UI v2 fixes: SDL3 double-click, unmounted focus, popup Z-order, HStack->VStack/Grid, UiDocument keys
    {
        UiContext ui;
        UiInput in{};
        in.windowWidth = 800.f;
        in.windowHeight = 600.f;
        in.dt = 1.f / 60.f;

        // 5a. SDL3 double-click: mouseDoubleClick is only true on mousePressed of click 2, NOT mouseReleased!
        bool expanded = false;
        UiTreeNodeResult r1{}, r2{};
        auto runTreeFrame = [&](bool down, bool pressed, bool released, bool dblOnFrame) {
            HudCanvas c;
            UiInput fi = in;
            fi.mouseX = 80.f;
            fi.mouseY = 30.f;
            fi.mouseDown = down;
            fi.mousePressed = pressed;
            fi.mouseReleased = released;
            fi.mouseDoubleClick = dblOnFrame;
            ui.beginFrame(c, fi);
            ui.beginPanel("tp", 10, 10, 300, 200);
            auto res = ui.treeNode("tn_1", "NodeA", 0, false, expanded, false);
            ui.endPanel();
            ui.endFrame();
            return res;
        };
        runTreeFrame(true, true, false, false);
        r1 = runTreeFrame(false, false, true, false);
        runTreeFrame(true, true, false, true);   // SDL3 sets mouseDoubleClick here
        r2 = runTreeFrame(false, false, true, false); // Release frame has mouseDoubleClick=false
        check(r1.clicked && !r1.doubleClicked && r2.doubleClicked,
              "treeNode detects doubleClicked reliably when mouseDoubleClick is on press frame");

        // 5b. Unmounted focused textInput clears focus cleanly
        std::string buf = "abc";
        {
            HudCanvas c;
            UiInput fi = in;
            fi.mouseX = 200.f;
            fi.mouseY = 36.f;
            fi.mouseDown = true;
            fi.mousePressed = true;
            ui.beginFrame(c, fi);
            ui.beginPanel("up", 10, 10, 300, 140);
            ui.textInput("unm_in", "Label", buf);
            ui.endPanel();
            ui.endFrame();
        }
        {
            // Next frame: textInput is unmounted (not drawn)
            HudCanvas c;
            ui.beginFrame(c, in);
            ui.beginPanel("up", 10, 10, 300, 140);
            ui.endPanel();
            ui.endFrame();
        }
        {
            HudCanvas c;
            ui.beginFrame(c, in);
            ui.beginPanel("up", 10, 10, 300, 140);
            ui.button("After");
            ui.endPanel();
            ui.endFrame();
        }
        check(!ui.wantCaptureKeyboard(),
              "Unmounting focused textInput clears keyboard focus cleanly");

        // 5c. Popup / dropdown Z-order click-through blocking
        int ddIdx = 0;
        static constexpr std::array<std::string_view, 3> kOpts{"One", "Two", "Three"};
        bool underlyingClicked = false;
        auto drawPopupTest = [&](float mx, float my, bool down, bool pressed, bool released) {
            HudCanvas c;
            UiInput fi = in;
            fi.mouseX = mx;
            fi.mouseY = my;
            fi.mouseDown = down;
            fi.mousePressed = pressed;
            fi.mouseReleased = released;
            ui.beginFrame(c, fi);
            ui.beginPanel("zp", 10, 10, 300, 260);
            ui.dropdown("z_dd", "Pick", ddIdx, kOpts);
            if (ui.button("BehindButton"))
                underlyingClicked = true;
            ui.endPanel();
            ui.endFrame();
            return c;
        };
        // Open dropdown at header (220, 36)
        drawPopupTest(220.f, 36.f, true, true, false);
        HudCanvas openC = drawPopupTest(220.f, 36.f, false, false, true);
        Vec2 optTwoPos{};
        bool foundTwo = false;
        for (const auto &it : openC.overlayLayers[110]) {
            if (it.kind == HudItemKind::Text && it.label == "Two") {
                optTwoPos = textCenter(it);
                foundTwo = true;
            }
        }
        check(foundTwo, "Dropdown option Two present on layer 110");
        drawPopupTest(optTwoPos.x, optTwoPos.y, true, true, false);
        drawPopupTest(optTwoPos.x, optTwoPos.y, false, false, true);
        check(ddIdx == 1 && !underlyingClicked,
              "Clicking open dropdown option does NOT click through to BehindButton underneath");

        // 5d. VStack & Grid inside HStack advance cursorX without overlapping
        HudCanvas hsc;
        ui.beginFrame(hsc, in);
        ui.beginPanel("hp", 10, 10, 600, 240);
        ui.beginHStack("hs");
        ui.beginVStack("vs1");
        ui.button("ColA1", 100.f);
        UiRect vs1Last = ui.lastItemRect();
        ui.endVStack();
        ui.beginVStack("vs2");
        ui.button("ColB1", 100.f);
        UiRect vs2First{};
        for (const auto &it : hsc.items) {
            if (it.kind == HudItemKind::Text && it.label == "ColB1")
                vs2First = {it.x, it.y, 100.f, 28.f};
        }
        ui.endVStack();
        ui.beginGrid("g1", 2, 28.f);
        UiRect gCell1 = ui.allocateRect(60.f, 28.f);
        UiRect gCell2 = ui.allocateRect(60.f, 28.f);
        ui.endGrid();
        ui.button("AfterGrid", 80.f);
        ui.endHStack();
        ui.endPanel();
        ui.endFrame();
        (void)vs1Last;
        check(vs2First.x >= 120.f && gCell2.x > gCell1.x,
              "VStack and Grid inside HStack advance horizontally without overlapping");

        // 5e. UiDocument unnamed sibling node keys do not collide
        auto parsed = UiDocument::parse(R"({
            "nodes": [
                { "type": "panel", "w": 300, "h": 260, "children": [
                    { "type": "vstack", "children": [
                        { "type": "slider", "label": "S1", "value": 0.2, "min": 0, "max": 1 }
                    ]},
                    { "type": "vstack", "children": [
                        { "type": "slider", "label": "S2", "value": 0.8, "min": 0, "max": 1 }
                    ]}
                ]}
            ]
        })");
        check(parsed && parsed.document != nullptr, "Parses unnamed nested UiDocument nodes");
        HudCanvas docC;
        ui.beginFrame(docC, in);
        parsed.document->draw(ui);
        ui.endFrame();
        bool saw020 = false, saw080 = false;
        for (const auto &it : docC.items) {
            if (it.kind == HudItemKind::Text) {
                if (it.label == "0.20") saw020 = true;
                if (it.label == "0.80") saw080 = true;
            }
        }
        check(saw020 && saw080,
              "UiDocument unnamed sibling nodes preserve distinct state keys without collision");
    }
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
        testMilestone2WorkspaceAssetsAndSerialization();
        testMilestone3EffectsAtmosphereAndAudio();
        testMilestone4TerrainDebugAndUiDesigner();
        testMilestone5ScriptingRuntimeAndExport();
        testPhase4StudioV2PresetsAndRoboto();
        testPhase6PureCppScripting();
        testWaveA1StudioAndUiRegressions();
        testWaveB1bStudioAndUi();
        std::cout << "PASS SosEditorTests (" << passed << " checks)\n";
        return 0;
    } catch (const std::exception &ex) {
        std::cerr << "FAIL SosEditorTests: " << ex.what() << "\n";
        return 1;
    }
}
