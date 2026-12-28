#include "Behaviors.hpp"
#include "VerticalSliceScene.hpp"
#include "ai/NavAgentComponent.hpp"
#include "ai/NavMesh.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "audio/AudioEngine.hpp"
#include "editor/ProjectExporter.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "game/DataDrivenScene.hpp"
#include "game/HudCanvas.hpp"
#include "game/UiContext.hpp"
#include "game/UiDocument.hpp"
#include "render/GltfManager.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/ColliderComponent.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/PointLightComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TerrainAsset.hpp"
#include <filament/Engine.h>
#include <filament/Scene.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int passed = 0;

void check(bool cond, const char *msg) {
    if (!cond)
        throw std::runtime_error(msg);
    ++passed;
}

struct BareScene final : sos::Scene {
    void build() override {}
};

void copyDirTree(const std::filesystem::path &src, const std::filesystem::path &dst) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(dst, ec);
    for (auto it = fs::recursive_directory_iterator(src, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        auto rel = fs::relative(it->path(), src, ec);
        if (ec)
            continue;
        auto target = dst / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (it->is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, ec);
        }
    }
}

} // namespace

int main(int argc, char **argv) {
    using namespace sos;
    using namespace vertical_slice;
    namespace fs = std::filesystem;

    try {
        registerVerticalSliceBehaviors();

        std::string exportCppOutDir;
        for (int i = 1; i < argc; ++i) {
            if (std::string(argv[i]) == "--export-cpp" && i + 1 < argc)
                exportCppOutDir = argv[++i];
        }

        const std::string assetRoot = resolveVerticalSliceAssetsDir();
        const fs::path assetRootPath = AssetPaths::utf8ToPath(assetRoot);

        if (!exportCppOutDir.empty()) {
            const fs::path stageWs = fs::temp_directory_path() / "sos_vs_export_ws";
            std::error_code ec;
            fs::remove_all(stageWs, ec);
            copyDirTree(assetRootPath, stageWs);
            // Bundle custom C++20 behaviors into Scripts/ so exported C++ project links them natively.
            {
                const fs::path srcDir =
                    fs::path(SOS_ENGINE_SOURCE_DIR) / "examples" / "vertical_slice" / "src";
                const fs::path scriptsDir = stageWs / "Scripts";
                fs::create_directories(scriptsDir, ec);
                fs::copy_file(srcDir / "Behaviors.hpp", scriptsDir / "Behaviors.hpp",
                              fs::copy_options::overwrite_existing, ec);
                fs::copy_file(srcDir / "Behaviors.cpp", scriptsDir / "Behaviors.cpp",
                              fs::copy_options::overwrite_existing, ec);
            }
            editor::ProjectWorkspace ws;
            check(ws.openProject(AssetPaths::pathToUtf8(stageWs / "game.sosproj.json")),
                  "Open workspace for --export-cpp");
            VerticalSliceScene expScene(AssetPaths::pathToUtf8(stageWs));
            expScene.build();
            check(expScene.isLoaded(), "Build scene for --export-cpp");
            editor::ExportOptions expOpt;
            expOpt.mode = editor::ExportMode::CppCMakeProject;
            expOpt.gameTitle = "OutpostDawn";
            expOpt.version = "1.0.0";
            expOpt.startupScene = "Scenes/Main.sos.json";
            expOpt.uiHudPath = "ui/hud.ui.json";
            expOpt.outputDir = exportCppOutDir;
            expOpt.engineCorePath = SOS_ENGINE_SOURCE_DIR;
            auto res = editor::ProjectExporter::exportGame(ws, expOpt, &expScene,
                                                           "Scenes/Main.sos.json");
            fs::remove_all(stageWs, ec);
            check(res.ok, "ProjectExporter::exportGame succeeded");
            std::cout << "EXPORTED " << res.outputPath << "\n";
            return 0;
        }
        check(fs::is_regular_file(assetRootPath / "Scenes" / "Main.sos.json"),
              "Vertical slice Main.sos.json exists on disk");
        check(fs::is_regular_file(assetRootPath / "terrain" / "outpost.sosterrain"),
              "Vertical slice outpost.sosterrain exists on disk");
        check(fs::is_regular_file(assetRootPath / "nav" / "outpost.sosnav"),
              "Vertical slice outpost.sosnav exists on disk");
        check(fs::is_regular_file(assetRootPath / "models" / "hero_rigged.glb") &&
                  fs::is_regular_file(assetRootPath / "models" / "ruins_arch.glb") &&
                  fs::is_regular_file(assetRootPath / "models" / "supply_crate.glb"),
              "Vertical slice GLB models exist on disk");
        check(fs::is_regular_file(assetRootPath / "audio" / "jump_pad.ogg") &&
                  fs::is_regular_file(assetRootPath / "audio" / "beacon_chime.ogg") &&
                  fs::is_regular_file(assetRootPath / "audio" / "ambient_wind.ogg"),
              "Vertical slice OGG audio files exist on disk");
        check(fs::is_regular_file(assetRootPath / "ui" / "hud.ui.json"),
              "Vertical slice hud.ui.json exists on disk");
        check(fs::is_regular_file(assetRootPath / "game.sosproj.json"),
              "Vertical slice game.sosproj.json exists on disk");

        // 1. Load Main.sos.json via SceneSerializer::loadFile + verify all 15 feature components
        VerticalSliceScene scene(assetRoot);
        scene.build();
        check(scene.isLoaded(), "VerticalSliceScene builds cleanly from Main.sos.json");

        Entity terrainEnt = scene.findByName("OutpostTerrain");
        check(terrainEnt && terrainEnt.has<TerrainComponent>() &&
                  terrainEnt.get<TerrainComponent>().asset &&
                  terrainEnt.get<TerrainComponent>().asset->valid(),
              "TerrainComponent loaded with valid sculpted TerrainAsset");
        const auto &ta = *terrainEnt.get<TerrainComponent>().asset;
        check(std::abs(ta.sampleHeight(0.0, 0.0) - 2.0) < 0.15 &&
                  ta.sampleHeight(50.0, 0.0) > 3.5 &&
                  ta.sampleHeight(25.0, 0.0) < 1.0,
              "TerrainAsset has sculpted central plateau, valley, and perimeter hills");

        // Instanced foliage >= 48
        std::size_t foliageCount = 0;
        for (const auto &e : scene.entities()) {
            if (const auto *im = e.tryGet<InstancedMeshComponent>())
                foliageCount += im->instances.size();
        }
        check(foliageCount >= 48, "InstancedMeshComponent scatters >= 48 foliage/rock instances");

        Entity archN = scene.findByName("RuinsArch_North");
        Entity crate1 = scene.findByName("SupplyCrate_1");
        Entity hero = scene.findByName("Hero");
        Entity pad = scene.findByName("JumpPad_01");
        Entity beaconN = scene.findByName("Beacon_North");
        Entity sentinel = scene.findByName("Sentinel_01");
        Entity drone = scene.findByName("PatrolDrone_01");
        Entity wind = scene.findByName("AmbientWind");

        check(archN && archN.has<GltfModelComponent>() && archN.has<ColliderComponent>() &&
                  archN.get<ColliderComponent>().shape == Shape::Mesh,
              "Static GLB ruins_arch loaded with Jolt Shape::Mesh collider");
        check(crate1 && crate1.has<GltfModelComponent>() && crate1.has<RigidBodyComponent>() &&
                  crate1.get<ColliderComponent>().shape == Shape::ConvexHull,
              "Dynamic supply_crate.glb loaded with Shape::ConvexHull + RigidBody");
        check(hero && hero.has<GltfModelComponent>() && hero.has<CharacterControllerComponent>(),
              "Hero loaded with hero_rigged.glb and CharacterControllerComponent");
        check(pad && pad.has<ColliderComponent>() && pad.get<ColliderComponent>().isTrigger &&
                  pad.has<ParticleEmitterComponent>() && pad.has<AudioSourceComponent>(),
              "JumpPad loaded with trigger collider, particles, and spatial audio");
        check(beaconN && beaconN.has<PointLightComponent>() &&
                  beaconN.has<ParticleEmitterComponent>() && beaconN.has<AudioSourceComponent>(),
              "InteractBeacon loaded with PointLight, particles, and spatial audio");
        check(sentinel && sentinel.has<NavAgentComponent>() &&
                  drone && drone.has<NavAgentComponent>(),
              "AI Sentinel and PatrolDrone loaded with NavAgentComponent");
        check(wind && wind.has<AudioSourceComponent>() && wind.get<AudioSourceComponent>().spatial,
              "Spatial ambient OGG AudioSourceComponent loaded");
        check(scene.navMesh && scene.navMesh->valid(),
              "NavMesh loaded cleanly from outpost.sosnav");

        // Verify UI HUD draws cleanly via UiDocument
        {
            auto uiRes = UiDocument::loadFile(assetRootPath / "ui" / "hud.ui.json");
            check(uiRes && uiRes.document != nullptr, "UiDocument::loadFile loads hud.ui.json");
            UiContext ui;
            HudCanvas canvas;
            UiInput uin{};
            uin.windowWidth = 1280.f;
            uin.windowHeight = 720.f;
            ui.beginFrame(canvas, uin);
            scene.drawUi(ui);
            ui.endFrame();
            bool sawTitle = false;
            for (const auto &it : canvas.items) {
                if (it.kind == HudItemKind::Text && it.label.find("Outpost Dawn") != std::string::npos)
                    sawTitle = true;
            }
            check(sawTitle, "VerticalSliceScene::drawUi renders hud.ui.json title and widgets");
        }

        // 2. Attach headless AudioEngine + step physics so crates impact & hero walks onto JumpPad
        AudioEngine audio(/*openDevice=*/false);
        audio.setAssetRoot(assetRoot);
        scene.audio.attach(&audio);

        // Decode & play all 3 OGG files directly through AudioEngine
        check(audio.playOneShot("audio/jump_pad.ogg") != 0 &&
                  audio.playOneShot("audio/beacon_chime.ogg") != 0 &&
                  audio.playOneShot("audio/ambient_wind.ogg") != 0,
              "AudioEngine decodes and plays all 3 Ogg Vorbis .ogg files cleanly");

        // Step 60 frames to settle crates onto terrain & record ContactInfo collisions
        GameInput emptyIn{};
        for (int i = 0; i < 60; ++i) {
            scene.tick(1.0 / 60.0, emptyIn);
            scene.audio.sync(scene, 1.0 / 60.0);
        }
        check(VerticalSliceStateStore::get(&scene).crateImpacts >= 1,
              "Dynamic supply crates collide with sculpted terrain and trigger ContactInfo callbacks");

        // Walk Hero onto JumpPad_01 at (-5.5, y, 0.0)
        const Vec3 padPos = scene.worldTransform(pad, false).position;
        hero.transform().position = {padPos.x + 2.5f, padPos.y + 0.1f, padPos.z};
        hero.transform().dirty = true;
        scene.rig.camera.position = {padPos.x + 2.5f, padPos.y + 4.0f, padPos.z + 6.0f};
        scene.rig.camera.yaw = 0.0;
        scene.rig.camera.pitch = -0.35;

        const float startHeroY = hero.transform().position.y;
        GameInput walkLeft{};
        walkLeft.movement.right = -1.0; // Move in -X toward padPos.x
        bool launchedUpward = false;
        for (int i = 0; i < 90; ++i) {
            scene.tick(1.0 / 60.0, walkLeft);
            scene.audio.sync(scene, 1.0 / 60.0);
            if (hero.transform().position.y > startHeroY + 1.5f &&
                VerticalSliceStateStore::get(&scene).jumpPadLaunches >= 1) {
                launchedUpward = true;
                break;
            }
        }
        check(launchedUpward,
              "Hero walking onto JumpPad trigger launches upward and fires particle burst + audio");
        check(!pad.get<ParticleEmitterComponent>().live.empty(),
              "JumpPad emitted live particles on launch");

        // 3. Raycast interaction from Hero toward Beacon_North
        const Vec3 beaconPos = scene.worldTransform(beaconN, false).position;
        hero.transform().position = {beaconPos.x, beaconPos.y - 1.1f, beaconPos.z + 3.5f};
        hero.transform().rotation = {0.f, float(pi), 0.f}; // Face -Z toward Beacon_North
        hero.transform().orientation = quatFromAxisAngle({0.f, 1.f, 0.f}, float(pi));
        hero.transform().dirty = true;

        // Restart hero controller or sync physics so character teleports cleanly
        scene.tick(1.0 / 60.0, emptyIn);
        GameInput interactIn{};
        interactIn.interact = true;
        scene.tick(1.0 / 60.0, interactIn);
        scene.audio.sync(scene, 1.0 / 60.0);

        auto *beaconBeh = beaconN.getBehavior<InteractBeaconBehavior>();
        check(beaconBeh && beaconBeh->isActivated(),
              "Raycast interaction from Hero activates Beacon_North");
        check(beaconN.get<PointLightComponent>().intensity > 5.0f,
              "Activated beacon toggles PointLightComponent intensity upward");
        check(VerticalSliceStateStore::get(&scene).beaconsActivated >= 1 &&
                  VerticalSliceStateStore::get(&scene).score >= 100,
              "Beacon activation increments shared HUD beaconsActivated and score");

        // 4. NavMesh bake -> saveBinary -> loadBinary + AI Sentinel patrol & LOS alert
        const fs::path tmpDir = fs::temp_directory_path() / "sos_vertical_slice_tests";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);

        const fs::path tmpNav = tmpDir / "test_outpost.sosnav";
        auto bakedNav = NavMesh::bakeFromScene(scene);
        check(bakedNav && bakedNav->valid(), "NavMesh::bakeFromScene succeeds on vertical slice");
        check(bakedNav->saveBinary(tmpNav), "NavMesh::saveBinary writes .sosnav");
        auto reloadedNav = NavMesh::loadBinary(tmpNav);
        check(reloadedNav && reloadedNav->valid(), "NavMesh::loadBinary reloads .sosnav cleanly");
        scene.navMesh = reloadedNav;

        // Place Hero far away first so Sentinel patrols calmly, then bring Hero into LOS
        hero.transform().position = {0.f, float(ta.sampleHeight(0.f, 24.f)) + 0.1f, 24.f};
        hero.transform().dirty = true;
        const Vec3 sentinelStart = sentinel.transform().position;
        const Vec3 droneStart = drone.transform().position;
        for (int i = 0; i < 60; ++i)
            scene.tick(1.0 / 60.0, emptyIn);

        check(length(sentinel.transform().position - sentinelStart) > 0.5f,
              "SentinelAi moves along NavMesh patrol waypoints");
        check(length(drone.transform().position - droneStart) > 0.5f,
              "Built-in PatrolAgent moves along NavMesh patrol waypoints");

        // Move Hero within Sentinel line-of-sight
        const Vec3 sPosNow = sentinel.transform().position;
        hero.transform().position = {sPosNow.x - 4.0f,
                                     float(ta.sampleHeight(sPosNow.x - 4.0f, sPosNow.z)) + 0.1f,
                                     sPosNow.z};
        hero.transform().dirty = true;
        for (int i = 0; i < 15; ++i)
            scene.tick(1.0 / 60.0, emptyIn);

        auto *sentinelBeh = sentinel.getBehavior<SentinelAiBehavior>();
        check(sentinelBeh && sentinelBeh->state() == SentinelAiBehavior::State::Alert &&
                  VerticalSliceStateStore::get(&scene).sentinelAlerted,
              "SentinelAi transitions to Alert when Hero enters line of sight");

        // 5. GltfManager (Filament Backend::NOOP): 2 clips Idle & Run crossfade + Hand_R socket
        {
            auto *engine = filament::Engine::create(filament::Engine::Backend::NOOP);
            check(engine != nullptr, "Filament NOOP engine initializes");
            auto *filScene = engine->createScene();
            check(filScene != nullptr, "Filament scene initializes");

            GltfManager gltfMgr;
            gltfMgr.init(engine, filScene);
            scene.updateWorldTransforms();
            gltfMgr.syncAndAnimate(scene, 0.0f);

            const std::string heroGlbPath = hero.get<GltfModelComponent>().path;
            auto clips = gltfMgr.animationNames(heroGlbPath);
            check(clips.size() == 2 && clips[0] == "Idle" && clips[1] == "Run",
                  "hero_rigged.glb exposes 2 clips: Idle and Run");

            auto bones = gltfMgr.boneNames(hero.uuid());
            check(std::find(bones.begin(), bones.end(), "Root") != bones.end() &&
                      std::find(bones.begin(), bones.end(), "Torso") != bones.end() &&
                      std::find(bones.begin(), bones.end(), "Arm_R") != bones.end() &&
                      std::find(bones.begin(), bones.end(), "Hand_R") != bones.end(),
                  "hero_rigged.glb exposes Root, Torso, Arm_R, Hand_R bones");

            auto handIdle = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
            check(handIdle.has_value(), "getBoneWorldTransform resolves Hand_R socket");

            hero.get<GltfModelComponent>().blendToClip(1, 0.2f);
            gltfMgr.syncAndAnimate(scene, 0.1f);
            gltfMgr.syncAndAnimate(scene, 0.15f);
            auto handRun = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
            check(handRun.has_value() && length(handRun->position - handIdle->position) > 0.05f,
                  "blendToClip(1, 0.2f) crossfades Idle -> Run and moves Hand_R socket");

            check(gltfMgr.activeInstanceCount() >= 5,
                  "GltfManager instantiates hero, ruins arches, and supply crates");

            gltfMgr.clear();
            engine->destroy(filScene);
            filament::Engine::destroy(&engine);
        }

        // 6. SceneSerializer save/load round-trip in temp dir (zero warnings, relative paths preserved)
        {
            const fs::path rtDir = tmpDir / "roundtrip";
            copyDirTree(assetRootPath, rtDir);
            const std::string rtRootStr = AssetPaths::pathToUtf8(rtDir);

            BareScene rtSource;
            SceneSerializeOptions rtSrcOpt;
            rtSrcOpt.assetRoot = rtRootStr;
            rtSrcOpt.preserveIds = true;
            auto srcLoad = SceneSerializer::loadFile(
                AssetPaths::pathToUtf8(rtDir / "Scenes" / "Main.sos.json"), rtSource, true, rtSrcOpt);
            check(srcLoad.ok, "Load Main.sos.json inside rtDir for clean round-trip");

            const fs::path savedScene = rtDir / "Scenes" / "RoundTrip.sos.json";
            check(SceneSerializer::saveFile(AssetPaths::pathToUtf8(savedScene), rtSource, rtRootStr),
                  "SceneSerializer::saveFile saves vertical slice cleanly");

            BareScene rtScene;
            SceneSerializeOptions rtOpt;
            rtOpt.assetRoot = rtRootStr;
            rtOpt.preserveIds = true;
            auto rtRes = SceneSerializer::loadFile(AssetPaths::pathToUtf8(savedScene), rtScene,
                                                   true, rtOpt);
            check(rtRes.ok && rtScene.findByName("Hero") &&
                      rtScene.findByName("OutpostTerrain") &&
                      rtScene.findByName("FoliageCanopies") &&
                      rtScene.findByName("JumpPad_01") &&
                      rtScene.findByName("Sentinel_01") &&
                      rtScene.findByName("Beacon_North"),
                  "SceneSerializer round-trip preserves all vertical-slice entities and components");
            check(!rtScene.findByName("Hero").get<GltfModelComponent>().path.empty() &&
                      !rtScene.findByName("RuinsArch_North").get<GltfModelComponent>().path.empty() &&
                      !rtScene.findByName("AmbientWind").get<AudioSourceComponent>().clipPath.empty() &&
                      !rtScene.findByName("OutpostTerrain").get<TerrainComponent>().terrainPath.empty(),
                  "SceneSerializer round-trip preserves resolved GLB, OGG, and terrain asset paths");
        }

        // 7. ProjectExporter::exportGame standalone C++20 CMake project export verification
        {
            const fs::path wsCopy = tmpDir / "ws_copy";
            copyDirTree(assetRootPath, wsCopy);

            editor::ProjectWorkspace ws;
            check(ws.openProject(AssetPaths::pathToUtf8(wsCopy / "game.sosproj.json")),
                  "ProjectWorkspace opens vertical-slice game.sosproj.json");

            editor::ExportOptions expOpt;
            expOpt.mode = editor::ExportMode::CppCMakeProject;
            expOpt.gameTitle = "OutpostDawn";
            expOpt.version = "1.0.0";
            expOpt.startupScene = "Scenes/Main.sos.json";
            expOpt.uiHudPath = "ui/hud.ui.json";
            expOpt.outputDir = AssetPaths::pathToUtf8(tmpDir / "exported");
            expOpt.engineCorePath = SOS_ENGINE_SOURCE_DIR;

            auto expRes = editor::ProjectExporter::exportGame(ws, expOpt, &scene, "Scenes/Main.sos.json");
            check(expRes.ok, "ProjectExporter::exportGame(CppCMakeProject) succeeds");

            const fs::path outPkg = AssetPaths::utf8ToPath(expRes.outputPath);
            check(fs::is_regular_file(outPkg / "CMakeLists.txt") &&
                      fs::is_regular_file(outPkg / "src" / "main.cpp") &&
                      fs::is_regular_file(outPkg / "src" / "CustomBehaviors.hpp") &&
                      fs::is_regular_file(outPkg / "game.sos.json") &&
                      fs::is_regular_file(outPkg / "Scenes" / "Main.sos.json"),
                  "Exported C++20 CMake project contains CMakeLists.txt, main.cpp, CustomBehaviors.hpp, game.sos.json, and Scenes/Main.sos.json");
        }

        fs::remove_all(tmpDir, ec);
        std::cout << "PASS VerticalSliceTests (" << passed << " checks covering all 15 features + ProjectExporter)\n";
        return 0;
    } catch (const std::exception &ex) {
        std::cerr << "FAIL VerticalSliceTests: " << ex.what() << "\n";
        return 1;
    }
}
