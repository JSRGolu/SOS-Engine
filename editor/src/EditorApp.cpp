#include "EditorApp.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/FontAsset.hpp"
#include "audio/AudioEngine.hpp"
#include "core/Log.hpp"
#include "core/Profile.hpp"
#include "editor/AssetActions.hpp"
#include "editor/AssetDatabase.hpp"
#include "editor/DebugVisualizer.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorPanels.hpp"
#include "editor/EditorState.hpp"
#include "editor/FileDialog.hpp"
#include "editor/GizmoController.hpp"
#include "editor/PieController.hpp"
#include "editor/ProjectExporter.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "editor/TerrainBrushTool.hpp"
#include "editor/UndoStack.hpp"
#include "editor/ViewportPicker.hpp"
#include "physics/JoltDebugDraw.hpp"
#include "platform/SdlInput.hpp"
#include "platform/SdlWindow.hpp"
#include "render/DebugDraw.hpp"
#include "render/FilamentHudRenderer.hpp"
#include "render/FilamentRenderer.hpp"
#include "render/FrameStats.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TimeOfDay.hpp"
#include <backend/PixelBufferDescriptor.h>
#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace sos::editor {
namespace {

void buildWorldGrid(DebugDraw &dbg, Vec3 camPos) {
    const double cx = std::floor(camPos.x / 5.0) * 5.0;
    const double cz = std::floor(camPos.z / 5.0) * 5.0;
    constexpr int halfExtent = 30;
    for (int i = -halfExtent; i <= halfExtent; ++i) {
        double wx = cx + double(i);
        double wz = cz + double(i);
        bool majorX = (int(std::llround(wx)) % 5) == 0;
        bool majorZ = (int(std::llround(wz)) % 5) == 0;
        float fade = 1.f - float(std::abs(i)) / float(halfExtent + 4);

        Vec3 colX = (std::abs(wx) < 1e-5) ? Vec3{0.26, 0.56, 0.96}
                                          : (majorX ? Vec3{0.42, 0.46, 0.50} : Vec3{0.26, 0.29, 0.33});
        float alphaX = (std::abs(wx) < 1e-5) ? 0.78f : (majorX ? 0.42f * fade : 0.22f * fade);
        dbg.line({wx, 0.0, cz - halfExtent}, {wx, 0.0, cz + halfExtent}, colX, alphaX, false);

        Vec3 colZ = (std::abs(wz) < 1e-5) ? Vec3{0.92, 0.28, 0.28}
                                          : (majorZ ? Vec3{0.42, 0.46, 0.50} : Vec3{0.26, 0.29, 0.33});
        float alphaZ = (std::abs(wz) < 1e-5) ? 0.78f : (majorZ ? 0.42f * fade : 0.22f * fade);
        dbg.line({cx - halfExtent, 0.0, wz}, {cx + halfExtent, 0.0, wz}, colZ, alphaZ, false);
    }
}

void buildSceneHelpers(DebugDraw &dbg, const Scene &scene, const EditorState &state,
                       const ViewportPicker &picker) {
    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        WorldTransform wt = scene.worldTransform(e, false);
        const bool sel = (e.id() == state.selectedId);

        if (const auto *pl = e.tryGet<PointLightComponent>()) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : pl->color;
            dbg.wireDiamond(wt.position, 0.28, col, 0.92f, sel);
            if (sel) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, pl->range, 32, col,
                               0.45f, false);
            }
        }
        if (const auto *rp = e.tryGet<ReflectionProbeComponent>()) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : Vec3{0.35, 0.85, 0.96};
            dbg.wireDiamond(wt.position, 0.32, col, 0.92f, sel);
            if (sel) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, rp->radius, 32,
                               col, 0.40f, false);
            }
        }
        if (const auto *as = e.tryGet<AudioSourceComponent>()) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : Vec3{0.96, 0.62, 0.26};
            dbg.wireDiamond(wt.position, 0.24, col, 0.90f, sel);
            if (sel && as->spatial) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, as->minDistance, 24,
                               col, 0.55f, false);
            }
        }
        if (e.has<ParticleEmitterComponent>()) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : Vec3{1.0, 0.52, 0.22};
            dbg.wireDiamond(wt.position, 0.22, col, 0.88f, sel);
        }
        if (e.has<TrailComponent>()) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : Vec3{0.32, 0.92, 1.0};
            dbg.wireDiamond(wt.position, 0.20, col, 0.88f, sel);
        }
        if (const auto *mc = e.tryGet<MeshComponent>();
            sel && mc && mc->asset && !mc->asset->empty()) {
            auto [lo, hi] = picker.meshLocalBounds(*mc->asset);
            dbg.wireBox(wt, lo, hi, {0.98, 0.74, 0.26}, 0.85f, false);
        } else if (const auto *gm = e.tryGet<GltfModelComponent>(); sel && gm) {
            auto [lo, hi] = picker.gltfLocalBounds(gm->path);
            dbg.wireBox(wt, lo, hi, {0.98, 0.74, 0.26}, 0.85f, false);
        }
    }
}

} // namespace

int runEditorApp(const EditorLaunchOptions &options) {
    Log::init("SosEditor");
    SdlWindow window("SOS Studio", options.width, options.height, false, true);
    if (!window.isOpen())
        throw std::runtime_error("SDL3 window initialization failed for SOS Studio");
    setActiveDialogWindow(&window);
    SdlInput input(window);

    auto resRoot = options.executablePath.empty()
                       ? AssetPaths::resourceRoot()
                       : AssetPaths::resourceRoot(AssetPaths::utf8ToPath(options.executablePath));
    if (!std::filesystem::exists(resRoot / "materials" / "sos_standard_pbr.filamat")) {
        auto cwd = std::filesystem::current_path();
        if (std::filesystem::exists(cwd / "materials" / "sos_standard_pbr.filamat"))
            resRoot = cwd;
    }
    PixelSize initWin = window.windowSize();
    FilamentRendererConfig filCfg;
    filCfg.nativeWindow = window.nativeWindowHandle();
    filCfg.width = std::max(1u, initWin.x);
    filCfg.height = std::max(1u, initWin.y);
    filCfg.preferOpenGl = options.preferOpenGl;
    filCfg.materialsDir = AssetPaths::pathToUtf8(resRoot / "materials");
    FilamentRenderer renderer(filCfg);
    if (!renderer.valid())
        throw std::runtime_error("FilamentRenderer initialization failed for SOS Studio");

    AudioEngine audioEngine(!options.smokeTest);
    bool pieMouseCaptured = false;

    auto setPieCapture = [&](bool cap) {
        if (pieMouseCaptured == cap)
            return;
        pieMouseCaptured = cap;
        window.setCursorVisible(!cap);
        window.setRelativeMouseMode(cap);
    };

    EditorScene scene;
    EditorState state;
    state.backendName = renderer.backendName();
    state.gltfAnimationNames = [&renderer](const std::string &p) {
        return renderer.gltfAnimationNames(p);
    };
    {
        auto robotoPath = resRoot / "assets" / "fonts" / "Roboto-Regular.ttf";
        if (!std::filesystem::exists(robotoPath)) {
            auto cwdFont = std::filesystem::current_path() / "assets" / "fonts" / "Roboto-Regular.ttf";
            if (std::filesystem::exists(cwdFont))
                robotoPath = cwdFont;
        }
        if (auto f14 = FontLoader::load(robotoPath, 14.f))
            state.uiFont = f14.value;
        else
            SOS_LOG_WARN("Roboto-Regular.ttf not found at " + AssetPaths::pathToUtf8(robotoPath));
        if (auto f12 = FontLoader::load(robotoPath, 12.f))
            state.uiFontSmall = f12.value;
        if (auto f16 = FontLoader::load(robotoPath, 16.f))
            state.uiFontBold = f16.value;
    }
    UndoStack undo;
    EditorCamera editorCam;
    ViewportPicker picker;
    GizmoController gizmo;
    PieController pie;
    EditorPanels panels;
    UiContext ui;
    UiContext previewUi;
    DebugDraw debugDraw;
    TerrainBrushTool terrainTool;
    TerrainBrushSettings terrainBrush;
    TerrainBrushHit lastTerrainHit{};

    ProjectWorkspace workspace;
    AssetDatabase assetDb;
    AssetCache assetCache;
    std::filesystem::path smokeTempDir;

    auto activateWorkspace = [&]() {
        assetDb.setRoot(workspace.rootDir());
        state.activeAssetFolder.clear();
        state.selectedAssetPath.clear();
        state.log("Workspace active: " + workspace.manifest().name + " (" + workspace.rootDir() +
                      ")",
                  EditorState::LogEntry::Level::Success);
    };

    if (!options.projectPath.empty()) {
        if (workspace.openProject(options.projectPath))
            activateWorkspace();
    } else if (options.smokeTest) {
        smokeTempDir = std::filesystem::temp_directory_path() / "sos_studio_smoke_proj";
        std::error_code ec;
        std::filesystem::remove_all(smokeTempDir, ec);
        if (workspace.createProject(AssetPaths::pathToUtf8(smokeTempDir), "SmokeProject")) {
            AssetActions::createMaterialAsset(workspace, "GoldMetal", 3);
            activateWorkspace();
        }
    } else {
        auto defaultDir = std::filesystem::current_path() / "SosProject";
        if (workspace.openFolder(AssetPaths::pathToUtf8(defaultDir)))
            activateWorkspace();
    }

    scene.audio.attach(&audioEngine);
    if (!options.openScenePath.empty()) {
        auto res = SceneSerializer::loadFile(options.openScenePath, scene, true,
                                             workspace.serializeOptions(&assetCache));
        if (res.ok) {
            state.currentScenePath = workspace.makeRelative(options.openScenePath);
            state.toasts.push("Opened " + state.currentScenePath);
            state.log("Opened scene: " + state.currentScenePath,
                      EditorState::LogEntry::Level::Success);
        } else {
            scene.buildDefault();
            state.toasts.push("Failed to open scene; loaded default", 4.f, {0.92, 0.30, 0.24});
            state.log("Failed to open scene: " + res.error, EditorState::LogEntry::Level::Error);
        }
    } else {
        scene.buildDefault();
        if (options.smokeTest && workspace.isOpen()) {
            // Seed a prefab inside smoke workspace so Assets Window has Material + Prefab!
            for (const auto &ep : scene.entities()) {
                if (ep.name() == "Hero Cube") {
                    AssetActions::saveSelectionAsPrefab(scene, workspace, ep.id(), "HeroCube");
                    break;
                }
            }
            assetDb.refresh();
        }
    }
    undo.clear();
    undo.markSaved();

    auto updateWindowTitle = [&]() {
        std::string proj = workspace.isOpen() ? (workspace.manifest().name + "  /  ") : "";
        std::string name =
            state.currentScenePath.empty() ? "Untitled Scene" : state.currentScenePath;
        window.setTitle("SOS Studio  -  " + proj + name + (undo.isDirty() ? " *" : ""));
    };
    updateWindowTitle();

    auto performSave = [&](const std::string &path) -> bool {
        if (path.empty())
            return false;
        std::string full = workspace.isOpen() ? workspace.resolveUtf8(path) : path;
        if (SceneSerializer::saveFile(full, scene, workspace.rootDir())) {
            state.currentScenePath = workspace.makeRelative(full);
            workspace.recordRecentScene(state.currentScenePath);
            undo.markSaved();
            assetDb.refresh();
            state.toasts.push("Saved " + state.currentScenePath, 2.5f, {0.22, 0.86, 0.62});
            state.log("Saved scene: " + state.currentScenePath,
                      EditorState::LogEntry::Level::Success);
            updateWindowTitle();
            return true;
        }
        state.toasts.push("Save failed: " + path, 4.f, {0.90, 0.26, 0.24});
        state.log("Save failed: " + path, EditorState::LogEntry::Level::Error);
        return false;
    };

    auto performLoad = [&](const std::string &path) -> bool {
        if (path.empty())
            return false;
        std::string full = workspace.isOpen() ? workspace.resolveUtf8(path) : path;
        auto res = SceneSerializer::loadFile(full, scene, true,
                                             workspace.serializeOptions(&assetCache));
        if (res.ok) {
            state.currentScenePath = workspace.makeRelative(full);
            workspace.recordRecentScene(state.currentScenePath);
            state.selectedId = 0;
            undo.clear();
            undo.markSaved();
            state.toasts.push("Loaded " + state.currentScenePath, 2.5f, {0.22, 0.86, 0.62});
            state.log("Loaded scene: " + state.currentScenePath,
                      EditorState::LogEntry::Level::Success);
            updateWindowTitle();
            return true;
        }
        state.toasts.push("Open failed: " + res.error, 4.f, {0.90, 0.26, 0.24});
        state.log("Open failed: " + res.error, EditorState::LogEntry::Level::Error);
        return false;
    };

    auto openSaveAs = [&]() {
        std::string defPath =
            state.currentScenePath.empty()
                ? (workspace.isOpen() ? workspace.resolveUtf8("Scenes/Main.sos.json")
                                      : "scene.sos.json")
                : workspace.resolveUtf8(state.currentScenePath);
        auto dlg = showSaveSceneDialog(defPath);
        if (dlg.supported) {
            if (dlg.path)
                performSave(*dlg.path);
        } else {
            state.pathModalOpen = true;
            state.pathModalIsSave = true;
            state.pathModalBuffer =
                state.currentScenePath.empty() ? "Scenes/Main.sos.json" : state.currentScenePath;
        }
    };

    auto openLoadDialog = [&]() {
        auto dlg = showOpenSceneDialog(workspace.isOpen() ? workspace.resolveUtf8("Scenes") : "");
        if (dlg.supported) {
            if (dlg.path)
                performLoad(*dlg.path);
        } else {
            state.pathModalOpen = true;
            state.pathModalIsSave = false;
            state.pathModalBuffer = state.currentScenePath;
        }
    };

    bool running = true;
    auto executePending = [&](EditorState::PendingAction pa) {
        if (pa == EditorState::PendingAction::NewScene) {
            scene.buildDefault();
            state.currentScenePath.clear();
            state.selectedId = 0;
            undo.clear();
            undo.markSaved();
            editorCam.reset();
            state.toasts.push("New Scene created");
            state.log("Created new default scene");
            updateWindowTitle();
        } else if (pa == EditorState::PendingAction::OpenScene) {
            openLoadDialog();
        } else if (pa == EditorState::PendingAction::OpenScenePath) {
            performLoad(state.pendingScenePath);
            state.pendingScenePath.clear();
        } else if (pa == EditorState::PendingAction::NewProject) {
            state.newProjectModalOpen = true;
            state.newProjectDirBuffer =
                AssetPaths::pathToUtf8(std::filesystem::current_path() / "NewSosGame");
        } else if (pa == EditorState::PendingAction::OpenProject) {
            auto dlg = showOpenProjectDialog(workspace.rootDir());
            if (dlg.supported && dlg.path && workspace.openProject(*dlg.path)) {
                activateWorkspace();
                state.toasts.push("Opened project: " + workspace.manifest().name, 2.5f,
                                  {0.22, 0.86, 0.62});
                updateWindowTitle();
            }
        } else if (pa == EditorState::PendingAction::ExitApp) {
            running = false;
        }
    };

    auto requestGuarded = [&](EditorState::PendingAction pa) {
        if (state.mode != EditorMode::Edit) {
            state.toasts.push("Stop Play Mode first", 2.5f, {0.96, 0.68, 0.30});
            return;
        }
        if (undo.isDirty()) {
            state.pendingAction = pa;
            state.unsavedModalOpen = true;
        } else {
            executePending(pa);
        }
    };

    InputMap pieInputMap = InputMap::defaults();
    auto prevClock = std::chrono::steady_clock::now();
    float prevMouseX = 0.f, prevMouseY = 0.f;
    bool hasPrevMouse = false;
    bool prevUiWantsKey = false, prevUiWantsMouse = false;
    UiRect prevVpRect{265.f, 66.f, 840.f, 580.f};
    FrameSize prevVpFrame = FrameSize::make({840, 580}, {840, 580}, 1.f);
    unsigned smokeFrame = 0;
    bool dumpIssued = false;
    FrameStatsTracker frameStatsTracker;

    while (running && window.isOpen()) {
        SOS_PROFILE_FRAME();
        SOS_PROFILE_SCOPE_N("EditorApp::frame");
        auto nowClock = std::chrono::steady_clock::now();
        double rawDt = std::chrono::duration<double>(nowClock - prevClock).count();
        prevClock = nowClock;
        double dt = options.smokeTest ? (1.0 / 60.0) : std::clamp(rawDt, 1e-4, 0.1);
        assetDb.update(float(dt));

        SdlFrameEvents sdlEv = input.poll(float(dt), pieMouseCaptured, prevUiWantsMouse,
                                          prevUiWantsKey, &pieInputMap);
        if (sdlEv.quitRequested)
            requestGuarded(EditorState::PendingAction::ExitApp);
        if (sdlEv.focusLost) {
            setPieCapture(false);
            if (gizmo.isDragging())
                gizmo.cancelDrag(scene);
            if (terrainTool.isStroking())
                terrainTool.endStroke(scene, undo);
        }

        PixelSize winSz = window.windowSize();
        PixelSize hostDrawable = window.drawableSize();
        if (window.isMinimized() || !winSz.x || !winSz.y || !hostDrawable.x || !hostDrawable.y) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        if (sdlEv.resized)
            renderer.resizeSwapChain(hostDrawable.x, hostDrawable.y);

        UiInput uiIn = sdlEv.ui;
        const bool ctrl = uiIn.modCtrl;
        const bool shift = uiIn.modShift;
        const bool lmb = input.mouseDown(MouseButton::Left);
        const bool rmb = input.mouseDown(MouseButton::Right);
        const bool mmb = input.mouseDown(MouseButton::Middle);

        bool keyNew = ctrl && input.keyPressed(KeyCode::N);
        bool keyOpen = ctrl && input.keyPressed(KeyCode::O);
        bool keySaveAs = ctrl && shift && input.keyPressed(KeyCode::S);
        bool keySave = ctrl && !shift && input.keyPressed(KeyCode::S);
        bool keyRedo = (ctrl && shift && input.keyPressed(KeyCode::Z)) ||
                       (ctrl && input.keyPressed(KeyCode::Y));
        bool keyUndo = ctrl && !shift && input.keyPressed(KeyCode::Z);
        bool keyDup = ctrl && input.keyPressed(KeyCode::D);
        bool keyDel = input.keyPressed(KeyCode::Delete);
        bool keyPlayToggle = input.keyPressed(KeyCode::F5);
        bool keyPauseToggle = input.keyPressed(KeyCode::F6);
        bool keyToolQ = !ctrl && input.keyPressed(KeyCode::Q);
        bool keyToolW = !ctrl && input.keyPressed(KeyCode::W);
        bool keyToolE = !ctrl && input.keyPressed(KeyCode::E);
        bool keyToolR = !ctrl && input.keyPressed(KeyCode::R);
        bool keyToggleSpace = !ctrl && input.keyPressed(KeyCode::X);
        bool keyToggleSnap = !ctrl && input.keyPressed(KeyCode::G);
        bool keyFocus = !ctrl && input.keyPressed(KeyCode::F);
        bool keyCycleShading = !ctrl && input.keyPressed(KeyCode::Z);
        bool escapeRaw = sdlEv.escapePressed;

        if (!hasPrevMouse) {
            prevMouseX = uiIn.mouseX;
            prevMouseY = uiIn.mouseY;
            hasPrevMouse = true;
        }
        float mouseDX = uiIn.mouseX - prevMouseX;
        float mouseDY = uiIn.mouseY - prevMouseY;
        prevMouseX = uiIn.mouseX;
        prevMouseY = uiIn.mouseY;

        if (options.smokeTest) {
            if (smokeFrame == 10 && workspace.isOpen()) {
                // Instantiate prefab & apply material asset in live smoke test!
                std::uint64_t pId = AssetActions::instantiatePrefabAsset(
                    scene, undo, state, workspace, assetCache, "Prefabs/HeroCube.sosprefab.json",
                    {-2.0, 1.5, 0.0});
                if (pId != 0)
                    AssetActions::applyMaterialAssetToEntity(
                        scene, undo, state, workspace, assetCache, pId,
                        "Assets/Materials/GoldMetal.sosmat.json");
            } else if (smokeFrame == 14) {
                // Milestone 3: exercise Effects & Atmosphere tabs, TimeOfDay, Particles & Trail orbit
                state.bottomTab = 1;
                state.effectsSubTab = 0;
                state.timeOfDayHour = 18.25f;
                TimeOfDay::apply(scene.lighting, double(state.timeOfDayHour),
                                 double(state.timeOfDayAzimuth), false);
                scene.invalidateReflectionProbes();
                EditorPanels::createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter, 0,
                                           workspace.serializeOptions(&assetCache));
                if (Entity pe = scene.find(state.selectedId)) {
                    if (auto *pt = pe.tryGet<ParticleEmitterComponent>())
                        pt->prewarm(0.5, pe.transform().position);
                }
                EditorPanels::createEntity(scene, undo, state, CreateEntityKind::Trail, 0,
                                           workspace.serializeOptions(&assetCache));
                state.previewEffectsInEdit = true;
                state.previewTrailOrbit = true;
            } else if (smokeFrame == 16) {
                state.effectsSubTab = 1;
                scene.lighting.post.bloom = true;
                scene.lighting.post.ambientOcclusion = true;
            } else if (smokeFrame == 18) {
                state.effectsSubTab = 2;
                state.dock.leftWidth = 300.f;
                state.dock.bottomHeight = 260.f;
            } else if (smokeFrame == 21) {
                state.effectsSubTab = 3;
                scene.audio.setReverb(ReverbPreset::Hall);
            } else if (smokeFrame == 22) {
                // Milestone 4: Blank-Canvas Terrain sculpt/paint + Debug Overlays + UI Designer
                state.bottomTab = 2;
                std::uint64_t tid = EditorPanels::createEntity(
                    scene, undo, state, CreateEntityKind::Terrain, 0,
                    workspace.serializeOptions(&assetCache));
                terrainBrush.enabled = true;
                terrainBrush.mode = TerrainBrushMode::RaiseLower;
                terrainTool.beginStroke(scene, tid, terrainBrush);
                terrainTool.applyStamp(scene, tid, {0, 0, 0}, 0.05, false, terrainBrush);
                terrainTool.endStroke(scene, undo);
                TerrainBrushTool::autoPaintSlopes(scene, undo, tid, 2, 20.f);
                state.showColliders = true;
                state.showCameraFrustum = true;
            } else if (smokeFrame == 23) {
                state.bottomTab = 3;
                state.centerMode = 1;
            } else if (smokeFrame == 24) {
                state.centerMode = 0;
                terrainBrush.enabled = false;
            } else if (smokeFrame == 25) {
                keyPlayToggle = true;
            } else if (smokeFrame == 40) {
                keyPauseToggle = true;
            } else if (smokeFrame == 45) {
                pie.stepFrame(scene, state);
            } else if (smokeFrame == 50) {
                keyPlayToggle = true;
            }
        }

        const bool uiWantsKey = ui.wantCaptureKeyboard() || ui.hasActiveModal();
        const bool uiWantsMouse = ui.wantsMouseAt(uiIn.mouseX, uiIn.mouseY) || ui.hasActiveDrag();
        prevUiWantsKey = uiWantsKey;
        prevUiWantsMouse = uiWantsMouse;
        const bool inViewport = prevVpRect.contains(uiIn.mouseX, uiIn.mouseY);

        if (escapeRaw && pieMouseCaptured)
            setPieCapture(false);

        lastTerrainHit = {};
        if (state.mode == EditorMode::Edit && !ui.hasActiveModal()) {
            double vpLocalX = double(uiIn.mouseX - prevVpRect.x);
            double vpLocalY = double(uiIn.mouseY - prevVpRect.y);

            if (state.centerMode == 0 && terrainBrush.enabled) {
                if (inViewport && !uiWantsMouse) {
                    Entity activeT =
                        TerrainBrushTool::resolveActiveTerrain(scene, state.selectedId);
                    lastTerrainHit = TerrainBrushTool::hitTest(
                        scene, editorCam, vpLocalX, vpLocalY, prevVpFrame,
                        activeT ? activeT.uuid() : 0);
                }
                if (terrainTool.isStroking()) {
                    if (uiIn.mouseDown && lastTerrainHit.hit) {
                        terrainTool.applyStamp(scene, lastTerrainHit.entityId,
                                               lastTerrainHit.worldPos, dt, uiIn.modShift,
                                               terrainBrush);
                    } else if (!uiIn.mouseDown) {
                        terrainTool.endStroke(scene, undo);
                        updateWindowTitle();
                    }
                } else if (inViewport && !uiWantsMouse && uiIn.mousePressed && !rmb &&
                           lastTerrainHit.hit) {
                    if (uiIn.modAlt) {
                        terrainBrush.flattenHeight = float(lastTerrainHit.worldPos.y);
                        state.toasts.push("Sampled Flatten Y = " +
                                              std::to_string(terrainBrush.flattenHeight).substr(0, 5),
                                          1.5f);
                    } else if (terrainTool.beginStroke(scene, lastTerrainHit.entityId,
                                                       terrainBrush)) {
                        terrainTool.applyStamp(scene, lastTerrainHit.entityId,
                                               lastTerrainHit.worldPos, dt, uiIn.modShift,
                                               terrainBrush);
                    }
                }
            }

            if (gizmo.isDragging()) {
                if (escapeRaw) {
                    gizmo.cancelDrag(scene);
                } else if (uiIn.mouseDown) {
                    gizmo.updateDrag(scene, state, editorCam, vpLocalX, vpLocalY, prevVpFrame);
                } else {
                    if (auto delta = gizmo.endDrag(scene)) {
                        undo.pushAlreadyExecuted(std::make_unique<TransformCommand>(
                            delta->entityId, delta->before, delta->after));
                        updateWindowTitle();
                    }
                }
            } else if (state.centerMode == 0 && inViewport && !uiWantsMouse) {
                if (!terrainBrush.enabled) {
                    gizmo.hitTest(scene, state, editorCam, vpLocalX, vpLocalY, prevVpFrame);
                    if (uiIn.mousePressed && !uiIn.modAlt) {
                        if (!gizmo.beginDrag(scene, state, editorCam, vpLocalX, vpLocalY,
                                             prevVpFrame)) {
                            auto hit = picker.pick(scene, editorCam, vpLocalX, vpLocalY, prevVpFrame);
                            state.selectedId = hit.entityId;
                        }
                    }
                }
                EditorCameraInput camIn{};
                camIn.mouseDeltaX = mouseDX;
                camIn.mouseDeltaY = mouseDY;
                camIn.scrollY = uiIn.scrollY;
                camIn.rmbDown = rmb;
                camIn.mmbDown = mmb;
                camIn.lmbDown = lmb;
                camIn.altDown = uiIn.modAlt;
                camIn.shiftDown = uiIn.modShift;
                camIn.ctrlDown = uiIn.modCtrl;
                camIn.dt = dt;
                if (rmb && !uiWantsKey) {
                    camIn.moveForward =
                        float(input.keyDown(KeyCode::W)) - float(input.keyDown(KeyCode::S));
                    camIn.moveRight =
                        float(input.keyDown(KeyCode::D)) - float(input.keyDown(KeyCode::A));
                    camIn.moveUp =
                        float(input.keyDown(KeyCode::E)) - float(input.keyDown(KeyCode::Q));
                }
                editorCam.update(camIn);
            }
            if (state.previewEffectsInEdit) {
                Entity orbitEnt =
                    (state.previewTrailOrbit && state.selectedId) ? scene.find(state.selectedId)
                                                                  : Entity{};
                if (orbitEnt && orbitEnt.has<TrailComponent>()) {
                    TrailComponent savedTrail = std::move(orbitEnt.get<TrailComponent>());
                    orbitEnt.remove<TrailComponent>();
                    scene.stepEffects(dt);
                    auto &tr = orbitEnt.emplace<TrailComponent>(std::move(savedTrail));
                    state.trailOrbitAngle += dt * 3.2;
                    const double a = state.trailOrbitAngle;
                    Vec3 orbitOff{std::cos(a) * 1.4, std::sin(a * 2.0) * 0.45, std::sin(a) * 1.4};
                    WorldTransform wt = scene.worldTransform(orbitEnt, false);
                    tr.step(dt, wt.position + orbitOff);
                } else {
                    scene.stepEffects(dt);
                }
            }
            scene.audio.sync(scene, dt, false, &editorCam.camera());
        } else if (state.mode == EditorMode::Playing) {
            if (uiIn.mousePressed && inViewport && !uiWantsMouse) {
                state.pieViewportFocused = true;
                if (scene.rig.mode == CameraMode::FirstPerson)
                    setPieCapture(true);
            }
            GameInput pieIn = sdlEv.game;
            pieIn.width = std::max(1u, unsigned(std::lround(prevVpRect.w)));
            pieIn.height = std::max(1u, unsigned(std::lround(prevVpRect.h)));
            pieIn.mouseX = double(uiIn.mouseX - prevVpRect.x);
            pieIn.mouseY = double(uiIn.mouseY - prevVpRect.y);
            pieIn.captured = pieMouseCaptured;
            if (!state.pieViewportFocused || uiWantsKey) {
                pieIn.movement = {};
                pieIn.jump = false;
                pieIn.lookX = 0.0;
                pieIn.lookY = 0.0;
            }
            scene.tick(dt, pieIn);
            scene.audio.sync(scene, dt);
            if (scene.takeRequestedQuit()) {
                setPieCapture(false);
                pie.stopPlay(scene, state);
                state.toasts.push("Play Mode Stopped (Script Quit)", 2.f, {0.96, 0.68, 0.30});
            } else if (auto reqScene = scene.takeRequestedScene()) {
                std::string rel = *reqScene;
                if (rel.find(".sos.json") == std::string::npos)
                    rel += ".sos.json";
                std::optional<std::filesystem::path> resolved;
                if (workspace.isOpen()) {
                    resolved = AssetPaths::resolveWithin(
                        AssetPaths::utf8ToPath(workspace.rootDir()), rel);
                    if (!resolved || !std::filesystem::is_regular_file(*resolved)) {
                        resolved = AssetPaths::resolveWithin(
                            AssetPaths::utf8ToPath(workspace.rootDir()), "Scenes/" + rel);
                    }
                }
                if (resolved && std::filesystem::is_regular_file(*resolved)) {
                    auto loadRes = SceneSerializer::loadFile(
                        AssetPaths::pathToUtf8(*resolved), scene, true,
                        workspace.serializeOptions(&assetCache, false));
                    if (loadRes.ok) {
                        if (workspace.isOpen())
                            scene.audio.setAssetRoot(workspace.rootDir());
                        state.toasts.push("PIE loaded scene: " + rel, 2.f);
                    } else {
                        state.log("PIE scene load failed: " + loadRes.error,
                                  EditorState::LogEntry::Level::Error);
                    }
                } else {
                    state.log("PIE requested scene not found within project: " + *reqScene,
                              EditorState::LogEntry::Level::Warn);
                }
            }
        }

        state.audioTelemetry = audioEngine.telemetry();
        state.audioDeviceOpen = audioEngine.isDeviceOpen();

        // --- Pass 1: Native SOS UI v2 Layout ---
        state.toasts.update(float(dt));
        HudCanvas canvas;
        auto actions = [&]() {
            SOS_PROFILE_SCOPE_N("EditorApp::ui");
            ui.beginFrame(canvas, uiIn);
            auto res = panels.draw(ui, scene, state, undo, editorCam, &workspace, &assetDb,
                                   &assetCache, &terrainBrush);
            ui.endFrame();
            return res;
        }();

        // Dispatch shortcuts
        auto serOpt = workspace.serializeOptions(&assetCache);
        const bool shortcutsAllowed = !uiWantsKey && !rmb;
        if (shortcutsAllowed && state.mode == EditorMode::Edit) {
            if (keyNew) actions.requestNew = true;
            if (keyOpen) actions.requestOpen = true;
            if (keySave) actions.requestSave = true;
            if (keySaveAs) actions.requestSaveAs = true;
            if (keyUndo && undo.undo(scene)) {
                if (state.selectedId && !scene.find(state.selectedId))
                    state.selectedId = 0;
                updateWindowTitle();
            }
            if (keyRedo && undo.redo(scene))
                updateWindowTitle();
            if (keyDup && state.selectedId)
                EditorPanels::duplicateEntity(scene, undo, state, state.selectedId, serOpt);
            if (keyDel && state.selectedId)
                EditorPanels::deleteEntity(scene, undo, state, state.selectedId, serOpt);
            if (keyToolQ) state.tool = GizmoTool::Select;
            if (keyToolW) state.tool = GizmoTool::Translate;
            if (keyToolE) state.tool = GizmoTool::Rotate;
            if (keyToolR) state.tool = GizmoTool::Scale;
            if (keyToggleSpace)
                state.space =
                    (state.space == GizmoSpace::World) ? GizmoSpace::Local : GizmoSpace::World;
            if (keyToggleSnap) state.snapEnabled = !state.snapEnabled;
            if (keyFocus && state.selectedId) actions.requestFocusSelected = true;
        }
        if (!uiWantsKey) {
            if (keyPlayToggle) actions.requestPlayToggle = true;
            if (keyPauseToggle) actions.requestPauseToggle = true;
        }

        // --- Handle Milestone 2 Asset, Project & Viewport Drop Actions ---
        if (actions.viewportDrop) {
            const auto &drop = *actions.viewportDrop;
            if (drop.type == "asset:model") {
                Vec3 pos = AssetActions::computeViewportDropPosition(
                    scene, picker, editorCam, actions.viewportDropX, actions.viewportDropY,
                    prevVpFrame, state.snapEnabled, state.snapTranslate);
                if (AssetActions::spawnModelAsset(scene, undo, state, workspace, assetCache,
                                                  drop.data, pos)) {
                    state.toasts.push("Spawned " + drop.label);
                    state.log("Spawned model: " + drop.data, EditorState::LogEntry::Level::Success);
                    updateWindowTitle();
                } else {
                    state.toasts.push("Failed to load model: " + drop.label, 3.5f,
                                      {0.90, 0.26, 0.24});
                }
            } else if (drop.type == "asset:prefab") {
                Vec3 pos = AssetActions::computeViewportDropPosition(
                    scene, picker, editorCam, actions.viewportDropX, actions.viewportDropY,
                    prevVpFrame, state.snapEnabled, state.snapTranslate);
                if (AssetActions::instantiatePrefabAsset(scene, undo, state, workspace, assetCache,
                                                         drop.data, pos)) {
                    state.toasts.push("Instantiated " + drop.label);
                    state.log("Instantiated prefab: " + drop.data,
                              EditorState::LogEntry::Level::Success);
                    updateWindowTitle();
                }
            } else if (drop.type == "asset:material") {
                auto hit = picker.pick(scene, editorCam, actions.viewportDropX,
                                       actions.viewportDropY, prevVpFrame);
                std::uint64_t targetId = hit.entityId ? hit.entityId : state.selectedId;
                if (targetId && AssetActions::applyMaterialAssetToEntity(
                                    scene, undo, state, workspace, assetCache, targetId, drop.data)) {
                    state.selectedId = targetId;
                    state.toasts.push("Applied " + drop.label);
                    updateWindowTitle();
                }
            } else if (drop.type == "asset:audio") {
                auto hit = picker.pick(scene, editorCam, actions.viewportDropX,
                                       actions.viewportDropY, prevVpFrame);
                std::uint64_t targetId = hit.entityId ? hit.entityId : state.selectedId;
                if (targetId && AssetActions::assignAudioToEntity(
                                    scene, undo, state, workspace, assetCache, targetId, drop.data)) {
                    state.selectedId = targetId;
                    state.toasts.push("Assigned audio " + drop.label);
                    updateWindowTitle();
                }
            }
        }

        if (!actions.requestSpawnModelPath.empty()) {
            if (AssetActions::spawnModelAsset(scene, undo, state, workspace, assetCache,
                                              actions.requestSpawnModelPath, editorCam.pivot())) {
                state.toasts.push("Spawned " + actions.requestSpawnModelPath);
                updateWindowTitle();
            }
        }
        if (!actions.requestInstantiatePrefabPath.empty()) {
            if (AssetActions::instantiatePrefabAsset(scene, undo, state, workspace, assetCache,
                                                     actions.requestInstantiatePrefabPath,
                                                     editorCam.pivot())) {
                state.toasts.push("Instantiated prefab");
                updateWindowTitle();
            }
        }
        if (!actions.requestApplyMaterialPath.empty() && state.selectedId) {
            if (AssetActions::applyMaterialAssetToEntity(scene, undo, state, workspace, assetCache,
                                                         state.selectedId,
                                                         actions.requestApplyMaterialPath)) {
                state.toasts.push("Applied material asset");
                updateWindowTitle();
            }
        }
        if (!actions.requestOpenScenePath.empty()) {
            state.pendingScenePath = actions.requestOpenScenePath;
            requestGuarded(EditorState::PendingAction::OpenScenePath);
        }
        if (actions.requestSavePrefabEntity != 0) {
            std::string rel =
                AssetActions::saveSelectionAsPrefab(scene, workspace, actions.requestSavePrefabEntity);
            if (!rel.empty()) {
                assetDb.refresh();
                state.toasts.push("Saved Prefab: " + rel, 2.5f, {0.22, 0.86, 0.62});
                state.log("Saved prefab: " + rel, EditorState::LogEntry::Level::Success);
            }
        }
        if (actions.requestSaveMaterialEntity != 0) {
            std::string rel = AssetActions::saveEntityMaterialAsAsset(
                scene, workspace, actions.requestSaveMaterialEntity);
            if (!rel.empty()) {
                assetDb.refresh();
                state.toasts.push("Saved Material: " + rel, 2.5f, {0.22, 0.86, 0.62});
                state.log("Saved material: " + rel, EditorState::LogEntry::Level::Success);
            }
        }
        if (!actions.requestPreviewAudioPath.empty()) {
            std::string fullPath =
                AssetPaths::pathToUtf8(workspace.resolvePath(actions.requestPreviewAudioPath));
            if (state.previewAudioHandle != 0)
                audioEngine.stopHandle(state.previewAudioHandle, 0.01f);
            state.previewAudioHandle =
                scene.audio.playOneShot(fullPath, 0.85f, 1.f, AudioBus::Ui);
            state.toasts.push("Playing: " + actions.requestPreviewAudioPath, 2.f);
        }
        if (actions.requestStopAudioPreview && state.previewAudioHandle != 0) {
            audioEngine.stopHandle(state.previewAudioHandle, 0.015f);
            state.previewAudioHandle = 0;
        }
        if (actions.requestImportAsset && workspace.isOpen()) {
            auto dlg = showImportAssetDialog();
            if (dlg.supported && dlg.path) {
                AssetKind k = AssetDatabase::classifyPath(*dlg.path, false);
                std::string folder = state.activeAssetFolder.empty()
                                         ? AssetDatabase::defaultImportFolder(k)
                                         : state.activeAssetFolder;
                std::string rel = workspace.importExternalFile(*dlg.path, folder);
                if (!rel.empty()) {
                    assetDb.refresh();
                    state.selectedAssetPath = rel;
                    state.toasts.push("Imported " + rel, 2.5f, {0.22, 0.86, 0.62});
                    state.log("Imported asset: " + rel, EditorState::LogEntry::Level::Success);
                } else {
                    state.toasts.push("Import failed", 3.f, {0.90, 0.26, 0.24});
                }
            }
        }
        if (actions.requestRefreshAssets) {
            assetDb.refresh();
            state.toasts.push("Assets refreshed", 1.5f);
        }
        if (actions.requestNewProject)
            requestGuarded(EditorState::PendingAction::NewProject);
        if (actions.requestOpenProject)
            requestGuarded(EditorState::PendingAction::OpenProject);
        if (actions.newProjectConfirmed && !actions.newProjectDir.empty()) {
            if (workspace.createProject(actions.newProjectDir, actions.newProjectName)) {
                activateWorkspace();
                scene.buildDefault();
                state.currentScenePath.clear();
                undo.clear();
                undo.markSaved();
                state.toasts.push("Created project: " + workspace.manifest().name, 2.5f,
                                  {0.22, 0.86, 0.62});
                updateWindowTitle();
            }
        }

        // Standard File/PIE/Camera actions
        if (actions.requestNew) requestGuarded(EditorState::PendingAction::NewScene);
        if (actions.requestOpen) requestGuarded(EditorState::PendingAction::OpenScene);
        if (actions.requestSave) {
            if (state.currentScenePath.empty()) openSaveAs();
            else performSave(state.currentScenePath);
        }
        if (actions.requestSaveAs) openSaveAs();
        if (actions.requestExportGame) {
            state.exportTitleBuffer =
                workspace.isOpen() ? workspace.manifest().name : "My SOS Game";
            state.exportStartupSceneBuffer = state.currentScenePath.empty()
                                                 ? "Scenes/Main.sos.json"
                                                 : state.currentScenePath;
            state.exportUiHudBuffer = state.uiDocPath;
            if (state.exportOutputDirBuffer.empty()) {
                auto base = workspace.isOpen() ? AssetPaths::utf8ToPath(workspace.rootDir())
                                               : std::filesystem::current_path();
                state.exportOutputDirBuffer = AssetPaths::pathToUtf8(base / "dist");
            }
            state.exportModalOpen = true;
        }
        if (actions.exportGameConfirmed) {
            static constexpr unsigned kExpW[3] = {1280u, 1920u, 1600u};
            static constexpr unsigned kExpH[3] = {720u, 1080u, 900u};
            int rIdx = std::clamp(state.exportResIdx, 0, 2);
            ExportOptions eOpt;
            eOpt.mode = state.exportModeIdx == 1 ? ExportMode::CppCMakeProject
                                                 : ExportMode::StandaloneApp;
            eOpt.gameTitle = state.exportTitleBuffer;
            eOpt.startupScene = state.exportStartupSceneBuffer;
            eOpt.uiHudPath = state.exportUiHudBuffer;
            eOpt.outputDir = state.exportOutputDirBuffer;
            eOpt.width = kExpW[rIdx];
            eOpt.height = kExpH[rIdx];
            eOpt.fullscreen = state.exportFullscreen;
            eOpt.antialiasing = state.antialiasing;
            eOpt.runtimeBinaryPath = ProjectExporter::locateRuntimeBinary(options.executablePath);
            auto eRes = ProjectExporter::exportGame(workspace, eOpt, &scene, state.currentScenePath);
            if (eRes) {
                bool missingExe =
                    (eOpt.mode == ExportMode::StandaloneApp && eRes.executablePath.empty());
                bool hasFilamat = false;
                if (eOpt.mode == ExportMode::StandaloneApp && !missingExe) {
                    std::error_code ec;
                    auto matDir = AssetPaths::utf8ToPath(eRes.outputPath) / "materials";
                    if (std::filesystem::exists(matDir, ec) &&
                        std::filesystem::is_directory(matDir, ec)) {
                        for (auto it = std::filesystem::directory_iterator(matDir, ec);
                             !ec && it != std::filesystem::directory_iterator();
                             it.increment(ec)) {
                            if (it->is_regular_file(ec) && it->path().extension() == ".filamat") {
                                hasFilamat = true;
                                break;
                            }
                        }
                    }
                }
                if (missingExe) {
                    state.toasts.push(
                        "Exported assets only (SosRuntime binary missing; build SosRuntime)",
                        4.f, {0.96, 0.68, 0.30});
                    state.log("Exported StandaloneApp without runtime executable (SosRuntime "
                              "missing) -> " +
                                  eRes.outputPath,
                              EditorState::LogEntry::Level::Warn);
                } else if (eOpt.mode == ExportMode::StandaloneApp && !hasFilamat) {
                    state.toasts.push(
                        "Exported with warning: compiled .filamat shaders missing in materials/",
                        4.f, {0.96, 0.68, 0.30});
                    state.log("Exported StandaloneApp (" + std::to_string(eRes.filesCopied) +
                                  " files) with missing .filamat shaders -> " + eRes.outputPath,
                              EditorState::LogEntry::Level::Warn);
                } else {
                    state.toasts.push("Exported to " + eRes.outputPath, 3.5f, {0.22, 0.86, 0.62});
                    state.log("Exported game (" + std::to_string(eRes.filesCopied) + " files) -> " +
                                  eRes.outputPath,
                              EditorState::LogEntry::Level::Success);
                }
            } else {
                state.toasts.push("Export failed: " + eRes.error, 4.f, {0.90, 0.26, 0.24});
                state.log("Export failed: " + eRes.error, EditorState::LogEntry::Level::Error);
            }
        }
        if (actions.requestExit) requestGuarded(EditorState::PendingAction::ExitApp);

        if (actions.unsavedSaveAndContinue) {
            bool saved =
                state.currentScenePath.empty() ? false : performSave(state.currentScenePath);
            if (!saved) {
                openSaveAs();
                saved = !undo.isDirty();
            }
            if (saved)
                executePending(state.pendingAction);
            state.pendingAction = EditorState::PendingAction::None;
        } else if (actions.unsavedDiscardAndContinue) {
            executePending(state.pendingAction);
            state.pendingAction = EditorState::PendingAction::None;
        }

        if (actions.pathModalConfirmed && !actions.pathModalValue.empty()) {
            if (actions.pathModalIsSave)
                performSave(actions.pathModalValue);
            else
                performLoad(actions.pathModalValue);
        }

        if (actions.requestPlayToggle) {
            if (state.mode == EditorMode::Edit) {
                gizmo.cancelDrag(scene);
                pie.startPlay(scene, state, workspace.serializeOptions(&assetCache, true));
                state.toasts.push("Play Mode Started", 2.f, {0.22, 0.86, 0.62});
            } else {
                setPieCapture(false);
                pie.stopPlay(scene, state);
                state.toasts.push("Play Mode Stopped", 2.f, {0.96, 0.68, 0.30});
            }
        }
        if (actions.requestPauseToggle) {
            setPieCapture(false);
            pie.togglePause(state);
        }
        if (actions.requestStepFrame)
            pie.stepFrame(scene, state);
        if (actions.requestFocusSelected && state.selectedId)
            editorCam.focusEntity(scene, state.selectedId);
        if (actions.requestResetCamera)
            editorCam.reset();
        if (actions.requestBakeNavGrid) {
            state.bakedNavGrid = NavMesh::bakeFromScene(scene);
            scene.navMesh = state.bakedNavGrid;
            state.showNavGridOverlay = true;
            state.toasts.push(state.bakedNavGrid ? "3D NavMesh baked (Recast/Detour)"
                                                 : "NavMesh bake failed (no walkable geo)",
                              2.5f,
                              state.bakedNavGrid ? Vec3{0.22, 0.86, 0.62}
                                                 : Vec3{0.92, 0.28, 0.24});
        }
        if (!actions.requestOpenUiDocPath.empty()) {
            auto full = workspace.resolvePath(actions.requestOpenUiDocPath);
            auto loadedUi = UiDocument::loadFile(full, &assetCache);
            if (loadedUi) {
                state.uiDoc = std::shared_ptr<UiDocument>(std::move(loadedUi.document));
                state.uiDocPath = actions.requestOpenUiDocPath;
                state.selectedUiPath = state.uiDoc->nodes.empty() ? std::vector<int>{}
                                                                  : std::vector<int>{0};
                state.dock.showBottom = true;
                state.bottomTab = 3;
                state.centerMode = 1;
                state.toasts.push("Opened UI: " + actions.requestOpenUiDocPath, 2.f);
            } else {
                state.toasts.push("UI load failed: " + loadedUi.error, 3.5f, {0.90, 0.26, 0.24});
            }
        }

        // --- Pass 2: Offscreen Filament 3D Scene Viewport ---
        FrameSize hostFrame = FrameSize::make(winSz, hostDrawable, 1.f);

        UiRect vp = actions.dock.center;
        prevVpRect = vp;
        PixelSize vpWin{std::max(1u, unsigned(std::lround(vp.w))),
                        std::max(1u, unsigned(std::lround(vp.h)))};
        PixelSize vpDraw{std::max(1u, unsigned(std::lround(vp.w * hostFrame.contentScale))),
                         std::max(1u, unsigned(std::lround(vp.h * hostFrame.contentScale)))};
        FrameSize vpFrame = FrameSize::make(vpWin, vpDraw, state.renderScale);
        prevVpFrame = vpFrame;

        const bool inEdit = (state.mode == EditorMode::Edit);
        const Camera &activeCam = inEdit ? editorCam.camera() : scene.rig.camera;
        const Projection &activeProj = inEdit ? editorCam.projection() : scene.rig.projection;

        if (shortcutsAllowed && inEdit && keyCycleShading) {
            state.shadingMode = ViewportShadingMode((int(state.shadingMode) + 1) % 4);
            state.wireframe = (state.shadingMode == ViewportShadingMode::Wireframe);
        }

        debugDraw.clear();
        if (inEdit) {
            if (state.showGrid)
                buildWorldGrid(debugDraw, activeCam.position);
            buildSceneHelpers(debugDraw, scene, state, picker);
            DebugOverlayFlags dbgFlags{state.showColliders,     state.showLightsOverlay,
                                       state.showAudioOverlay,  state.showProbesOverlay,
                                       state.showNavGridOverlay, state.showCameraFrustum};
            const NavMesh *activeNav =
                scene.navMesh ? scene.navMesh.get() : state.bakedNavGrid.get();
            DebugVisualizer::emit(debugDraw, scene, state, dbgFlags, activeNav);
            if (state.showColliders && scene.physics)
                scene.physics->drawDebug(debugDraw, activeCam.position);
            if (terrainBrush.enabled && lastTerrainHit.hit) {
                Entity te = scene.find(lastTerrainHit.entityId);
                const auto *ttc = te ? te.tryGet<TerrainComponent>() : nullptr;
                if (ttc && ttc->asset) {
                    TerrainBrushTool::emitBrushRing(debugDraw, *ttc->asset,
                                                    scene.worldTransform(te, false).position,
                                                    lastTerrainHit.worldPos, terrainBrush);
                }
            }
            if (!terrainBrush.enabled)
                gizmo.emitDebug(debugDraw, scene, state, editorCam);
        }

        filament::Texture *vpTex = renderer.renderSceneToTexture(
            scene, activeCam, activeProj, vpFrame.scene.x, vpFrame.scene.y, float(dt),
            state.shadingMode, inEdit ? &debugDraw : nullptr);

        // --- Pass 3: Composite Docked Studio UI + Live Viewport Texture via FilamentHudRenderer ---
        if (renderer.hud())
            renderer.hud()->bindExternalTexture(1, vpTex);

        const bool wantDump = !dumpIssued && !options.dumpFramePath.empty() && options.smokeTest &&
                              smokeFrame >= 5;

        renderer.presentOverlay(
            hostFrame,
            [&](filament::View &ov, FilamentHudRenderer &hud) {
                hud.draw(ov, canvas, hostFrame);

                // Milestone 4.1: Strict virtual-resolution sandboxed UI Designer preview
                if (state.centerMode == 1 && state.uiDoc && vp.w > 32.f && vp.h > 32.f) {
                    static constexpr PixelSize kVirtRes[3] = {{1280, 720}, {1920, 1080}, {390, 844}};
                    PixelSize vRes = kVirtRes[std::clamp(state.uiPreviewResIdx, 0, 2)];
                    const float pad = 18.f;
                    float availW = std::max(16.f, vp.w - pad * 2.f);
                    float availH = std::max(16.f, vp.h - pad * 2.f - 28.f);
                    float scale = std::min(availW / float(vRes.x), availH / float(vRes.y));
                    float dstW = float(vRes.x) * scale;
                    float dstH = float(vRes.y) * scale;
                    float dstX = vp.x + (vp.w - dstW) * 0.5f;
                    float dstY = vp.y + 34.f + (availH - dstH) * 0.5f;

                    UiInput pIn = uiIn;
                    pIn.windowWidth = float(vRes.x);
                    pIn.windowHeight = float(vRes.y);
                    pIn.mouseX = (uiIn.mouseX - dstX) / std::max(1e-4f, scale);
                    pIn.mouseY = (uiIn.mouseY - dstY) / std::max(1e-4f, scale);
                    if (uiIn.mouseX < dstX || uiIn.mouseX > dstX + dstW || uiIn.mouseY < dstY ||
                        uiIn.mouseY > dstY + dstH) {
                        pIn.mouseDown = pIn.mousePressed = pIn.mouseReleased = false;
                    }
                    HudCanvas previewCanvas;
                    previewCanvas.rect(0.f, 0.f, float(vRes.x), float(vRes.y), {0.10, 0.12, 0.16},
                                       1.f);
                    previewUi.beginFrame(previewCanvas, pIn);
                    state.uiDoc->draw(previewUi);
                    previewUi.endFrame();
                    hud.drawInRect(ov, previewCanvas, vRes, dstX, dstY, dstW, dstH, hostFrame);
                }
            },
            wantDump ? std::function<void()>([&]() {
                dumpIssued = true;
                struct DumpCtx {
                    std::vector<std::uint8_t> buf;
                    std::uint32_t w, h;
                    std::string path;
                };
                auto *ctx = new DumpCtx{
                    std::vector<std::uint8_t>(std::size_t(hostFrame.drawable.x) *
                                              hostFrame.drawable.y * 4),
                    hostFrame.drawable.x, hostFrame.drawable.y, options.dumpFramePath};
                filament::backend::PixelBufferDescriptor pbd(
                    ctx->buf.data(), ctx->buf.size(), filament::backend::PixelDataFormat::RGBA,
                    filament::backend::PixelDataType::UBYTE,
                    [](void *, size_t, void *u) {
                        auto *c = static_cast<DumpCtx *>(u);
                        std::ofstream out(AssetPaths::utf8ToPath(c->path), std::ios::binary);
                        if (out) {
                            out << "P6\n" << c->w << " " << c->h << "\n255\n";
                            for (std::size_t i = 0; i < std::size_t(c->w) * c->h; ++i) {
                                out.write(reinterpret_cast<const char *>(c->buf.data() + i * 4), 3);
                            }
                        }
                        delete c;
                    },
                    ctx);
                renderer.renderer()->readPixels(0, 0, ctx->w, ctx->h, std::move(pbd));
            })
                     : std::function<void()>{});

        auto rStats = renderer.lastStats();
        auto fStats = frameStatsTracker.sample(rawDt * 1000.0);
        state.drawCalls = rStats.drawCalls;
        state.triangles = rStats.triangles;
        state.frameMs = float(fStats.avgFrameMs > 0.0 ? fStats.avgFrameMs : fStats.frameMs);
        state.fps = float(fStats.fps > 0.0 ? fStats.fps : 60.0);

        if (options.smokeTest) {
            ++smokeFrame;
            if (smokeFrame >= 60) {
                std::cout << "PASS SosEditor v2 smoke test: 60 frames (Filament + Jolt + SDL3 + "
                             "Roboto + M2 Assets + M3 Effects + M4 Terrain/DebugVis/UiDesigner + "
                             "PIE)\n";
                break;
            }
        }
    }

    setPieCapture(false);
    setActiveDialogWindow(nullptr);
    if (dumpIssued && renderer.engine())
        renderer.engine()->flushAndWait();
    if (renderer.hud())
        renderer.hud()->clearExternalTextures();
    renderer.shutdown();
    Log::shutdown();
    if (!smokeTempDir.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(smokeTempDir, ec);
    }
    return 0;
}

} // namespace sos::editor
