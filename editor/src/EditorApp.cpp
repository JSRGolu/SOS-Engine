#include "EditorApp.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "audio/AudioDevice.hpp"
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
#include "game/WindowSurface.hpp"
#include "input/RelativeMouse.hpp"
#include "render/DebugDraw.hpp"
#include "render/FrameStats.hpp"
#include "render/HudOverlay.hpp"
#include "render/PresentPass.hpp"
#include "render/RenderTarget.hpp"
#include "render/Renderer.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TimeOfDay.hpp"
#include <SFML/Window/Clipboard.hpp>
#include <SFML/Window/Event.hpp>
#include <SFML/Window/Keyboard.hpp>
#include <SFML/Window/Mouse.hpp>
#include <SFML/Window/Window.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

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
        }
    }
}

Antialiasing resolveAa(Antialiasing req, int maxSamples) {
    if (req == Antialiasing::Msaa4)
        return maxSamples >= 4 ? Antialiasing::Msaa4
                               : (maxSamples >= 2 ? Antialiasing::Msaa2 : Antialiasing::Off);
    if (req == Antialiasing::Msaa2)
        return maxSamples >= 2 ? Antialiasing::Msaa2 : Antialiasing::Off;
    return req;
}

} // namespace

int runEditorApp(const EditorLaunchOptions &options) {
    sf::Window window(sf::VideoMode(options.width, options.height), "SOS Studio",
                      sf::Style::Default,
                      sf::ContextSettings(24, 0, 0, 3, 3, sf::ContextSettings::Core));
    auto ctx = window.getSettings();
    if (!window.isOpen() || !(ctx.attributeFlags & sf::ContextSettings::Core) ||
        ctx.majorVersion * 10 + ctx.minorVersion < 33) {
        throw std::runtime_error("OpenGL 3.3 Core context required for SOS Studio");
    }
    window.setKeyRepeatEnabled(true);
    requestHighDpi(window, true);
    window.setVerticalSyncEnabled(!options.smokeTest);

    GlFunctions gl;
    Renderer renderer(gl);
    renderer.linearOutput = true;
    RenderTarget hdrTarget(gl);
    PresentPass present(gl);
    HudOverlay hud(gl);
    FrameStats stats(gl);
    renderer.stats = &stats;
    const int maxSamples = RenderTarget::maxSupportedSamples();
    AudioDevice audioDevice(!options.smokeTest);
    RelativeMouse relMouse(window);
    bool pieMouseCaptured = false;

    auto setPieCapture = [&](bool cap) {
        if (pieMouseCaptured == cap)
            return;
        pieMouseCaptured = cap;
        window.setMouseCursorVisible(!cap);
        window.setMouseCursorGrabbed(cap);
        relMouse.capture(cap);
    };

    EditorScene scene;
    EditorState state;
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

    scene.audio.attach(&audioDevice.mixer());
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

    sf::Clock frameClock;
    sf::Clock clickClock;
    float lastClickX = -999.f, lastClickY = -999.f;
    float prevMouseX = 0.f, prevMouseY = 0.f;
    bool hasPrevMouse = false;
    bool prevLmb = false, prevRmb = false, prevMmb = false;
    UiRect prevVpRect{265.f, 66.f, 840.f, 580.f};
    FrameSize prevVpFrame = FrameSize::make({840, 580}, {840, 580}, 1.f);
    unsigned smokeFrame = 0;

    while (running && window.isOpen()) {
        double dt = frameClock.restart().asSeconds();
        if (options.smokeTest)
            dt = 1.0 / 60.0;
        dt = std::clamp(dt, 1e-4, 0.1);
        assetDb.update(float(dt));

        UiInput uiIn{};
        uiIn.dt = float(dt);
        bool keyNew = false, keyOpen = false, keySave = false, keySaveAs = false;
        bool keyUndo = false, keyRedo = false, keyDup = false, keyDel = false;
        bool keyFocus = false, keyPlayToggle = false, keyPauseToggle = false;
        bool keyToolQ = false, keyToolW = false, keyToolE = false, keyToolR = false;
        bool keyToggleSpace = false, keyToggleSnap = false;
        bool escapeRaw = false;

        sf::Event ev{};
        while (window.pollEvent(ev)) {
            if (ev.type == sf::Event::Closed) {
                requestGuarded(EditorState::PendingAction::ExitApp);
            } else if (ev.type == sf::Event::LostFocus) {
                setPieCapture(false);
            } else if (ev.type == sf::Event::MouseWheelScrolled) {
                if (ev.mouseWheelScroll.wheel == sf::Mouse::VerticalWheel)
                    uiIn.scrollY += ev.mouseWheelScroll.delta;
            } else if (ev.type == sf::Event::TextEntered) {
                std::uint32_t u = ev.text.unicode;
                if (u >= 0x20u && u <= 0x7Eu)
                    uiIn.textEntered.push_back(char(u));
            } else if (ev.type == sf::Event::KeyPressed) {
                using K = sf::Keyboard;
                const bool ctrl = ev.key.control || ev.key.system;
                const bool shift = ev.key.shift;
                if (ev.key.code == K::Escape) {
                    escapeRaw = true;
                    uiIn.keyEscape = true;
                } else if (ev.key.code == K::Backspace) uiIn.keyBackspace = true;
                else if (ev.key.code == K::Delete) { uiIn.keyDelete = true; keyDel = true; }
                else if (ev.key.code == K::Enter) { uiIn.keyEnter = true; uiIn.navAccept = true; }
                else if (ev.key.code == K::Tab) uiIn.keyTab = true;
                else if (ev.key.code == K::Home) uiIn.keyHome = true;
                else if (ev.key.code == K::End) uiIn.keyEnd = true;
                else if (ev.key.code == K::Up) uiIn.navUp = true;
                else if (ev.key.code == K::Down) uiIn.navDown = true;
                else if (ev.key.code == K::Left) uiIn.navLeft = true;
                else if (ev.key.code == K::Right) uiIn.navRight = true;
                else if (ctrl && ev.key.code == K::C) uiIn.keyCopy = true;
                else if (ctrl && ev.key.code == K::V) uiIn.keyPaste = true;
                else if (ctrl && ev.key.code == K::A) uiIn.keySelectAll = true;
                else if (ctrl && ev.key.code == K::N) keyNew = true;
                else if (ctrl && ev.key.code == K::O) keyOpen = true;
                else if (ctrl && shift && ev.key.code == K::S) keySaveAs = true;
                else if (ctrl && ev.key.code == K::S) keySave = true;
                else if (ctrl && shift && ev.key.code == K::Z) keyRedo = true;
                else if (ctrl && ev.key.code == K::Z) keyUndo = true;
                else if (ctrl && ev.key.code == K::Y) keyRedo = true;
                else if (ctrl && ev.key.code == K::D) keyDup = true;
                else if (ev.key.code == K::F5) keyPlayToggle = true;
                else if (ev.key.code == K::F6) keyPauseToggle = true;
                else if (!ctrl) {
                    if (ev.key.code == K::Q) keyToolQ = true;
                    else if (ev.key.code == K::W) keyToolW = true;
                    else if (ev.key.code == K::E) keyToolE = true;
                    else if (ev.key.code == K::R) keyToolR = true;
                    else if (ev.key.code == K::X) keyToggleSpace = true;
                    else if (ev.key.code == K::G) keyToggleSnap = true;
                    else if (ev.key.code == K::F) keyFocus = true;
                }
            }
        }

        auto winSz = window.getSize();
        if (!winSz.x || !winSz.y) {
            sf::sleep(sf::milliseconds(16));
            continue;
        }
        auto mpos = sf::Mouse::getPosition(window);
        bool lmb = window.hasFocus() && sf::Mouse::isButtonPressed(sf::Mouse::Left);
        bool rmb = window.hasFocus() && sf::Mouse::isButtonPressed(sf::Mouse::Right);
        bool mmb = window.hasFocus() && sf::Mouse::isButtonPressed(sf::Mouse::Middle);

        uiIn.windowWidth = float(winSz.x);
        uiIn.windowHeight = float(winSz.y);
        uiIn.mouseX = float(mpos.x);
        uiIn.mouseY = float(mpos.y);
        uiIn.mouseDown = lmb;
        uiIn.mousePressed = lmb && !prevLmb;
        uiIn.mouseReleased = !lmb && prevLmb;
        uiIn.mouseRightDown = rmb;
        uiIn.mouseRightPressed = rmb && !prevRmb;
        uiIn.mouseRightReleased = !rmb && prevRmb;
        uiIn.modShift = sf::Keyboard::isKeyPressed(sf::Keyboard::LShift) ||
                        sf::Keyboard::isKeyPressed(sf::Keyboard::RShift);
        uiIn.modCtrl = sf::Keyboard::isKeyPressed(sf::Keyboard::LControl) ||
                       sf::Keyboard::isKeyPressed(sf::Keyboard::RControl) ||
                       sf::Keyboard::isKeyPressed(sf::Keyboard::LSystem) ||
                       sf::Keyboard::isKeyPressed(sf::Keyboard::RSystem);
        uiIn.modAlt = sf::Keyboard::isKeyPressed(sf::Keyboard::LAlt) ||
                      sf::Keyboard::isKeyPressed(sf::Keyboard::RAlt);
        if (uiIn.keyPaste)
            uiIn.clipboardText = sf::Clipboard::getString().toAnsiString();
        uiIn.onSetClipboard = [](std::string_view t) { sf::Clipboard::setString(std::string(t)); };

        if (uiIn.mousePressed) {
            float dx = uiIn.mouseX - lastClickX;
            float dy = uiIn.mouseY - lastClickY;
            if (clickClock.getElapsedTime().asSeconds() <= 0.32f && dx * dx + dy * dy <= 25.f)
                uiIn.mouseDoubleClick = true;
            clickClock.restart();
            lastClickX = uiIn.mouseX;
            lastClickY = uiIn.mouseY;
        }

        if (!hasPrevMouse) {
            prevMouseX = uiIn.mouseX;
            prevMouseY = uiIn.mouseY;
            hasPrevMouse = true;
        }
        float mouseDX = uiIn.mouseX - prevMouseX;
        float mouseDY = uiIn.mouseY - prevMouseY;
        prevMouseX = uiIn.mouseX;
        prevMouseY = uiIn.mouseY;
        prevLmb = lmb;
        prevRmb = rmb;
        prevMmb = mmb;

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
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::W)) -
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::S));
                    camIn.moveRight =
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::D)) -
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::A));
                    camIn.moveUp =
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::E)) -
                        float(sf::Keyboard::isKeyPressed(sf::Keyboard::Q));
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
            renderer.advanceTime(dt);
        } else if (state.mode == EditorMode::Playing) {
            if (uiIn.mousePressed && inViewport && !uiWantsMouse) {
                state.pieViewportFocused = true;
                if (scene.rig.mode == CameraMode::FirstPerson)
                    setPieCapture(true);
            }
            GameInput pieIn{};
            pieIn.width = std::max(1u, unsigned(std::lround(prevVpRect.w)));
            pieIn.height = std::max(1u, unsigned(std::lround(prevVpRect.h)));
            pieIn.mouseX = double(uiIn.mouseX - prevVpRect.x);
            pieIn.mouseY = double(uiIn.mouseY - prevVpRect.y);
            pieIn.mouseLeft = {lmb, uiIn.mousePressed, uiIn.mouseReleased};
            pieIn.mouseRight = {rmb, uiIn.mouseRightPressed, uiIn.mouseRightReleased};
            pieIn.scrollY = double(uiIn.scrollY);
            pieIn.captured = pieMouseCaptured;
            if (state.pieViewportFocused && !uiWantsKey) {
                pieIn.movement.forward =
                    double(sf::Keyboard::isKeyPressed(sf::Keyboard::W)) -
                    double(sf::Keyboard::isKeyPressed(sf::Keyboard::S));
                pieIn.movement.right =
                    double(sf::Keyboard::isKeyPressed(sf::Keyboard::D)) -
                    double(sf::Keyboard::isKeyPressed(sf::Keyboard::A));
                pieIn.movement.sprint = uiIn.modShift;
                pieIn.jump = sf::Keyboard::isKeyPressed(sf::Keyboard::Space);
                if (pieMouseCaptured) {
                    auto d = relMouse.consume();
                    pieIn.lookX = d.x;
                    pieIn.lookY = d.y;
                }
            }
            scene.tick(dt, pieIn);
            renderer.advanceTime(dt);
            scene.audio.sync(scene, dt);
        }

        state.audioTelemetry = audioDevice.mixer().telemetry();
        state.audioDeviceOpen = audioDevice.isOutputOpen();

        // --- Pass 1: Native SOS UI v2 Layout ---
        state.toasts.update(float(dt));
        HudCanvas canvas;
        ui.beginFrame(canvas, uiIn);
        auto actions = panels.draw(ui, scene, state, undo, editorCam, &workspace, &assetDb,
                                   &assetCache, &terrainBrush);
        ui.endFrame();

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
            auto res = assetCache.sound(workspace.resolvePath(actions.requestPreviewAudioPath));
            if (res && res.value) {
                if (state.previewAudioHandle != 0)
                    audioDevice.mixer().stopVoice(state.previewAudioHandle, 0.01f);
                state.previewAudioHandle =
                    scene.audio.playOneShot(res.value, 0.85f, 1.f, AudioBus::Ui);
                state.toasts.push("Playing: " + actions.requestPreviewAudioPath, 2.f);
            }
        }
        if (actions.requestStopAudioPreview && state.previewAudioHandle != 0) {
            audioDevice.mixer().stopVoice(state.previewAudioHandle, 0.015f);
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
            eOpt.runtimeBinaryPath = ProjectExporter::locateRuntimeBinary();
            auto eRes = ProjectExporter::exportGame(workspace, eOpt, &scene, state.currentScenePath);
            if (eRes) {
                state.toasts.push("Exported to " + eRes.outputPath, 3.5f, {0.22, 0.86, 0.62});
                state.log("Exported game (" + std::to_string(eRes.filesCopied) + " files) -> " +
                              eRes.outputPath,
                          EditorState::LogEntry::Level::Success);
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
                pie.stopPlay(scene, state, &audioDevice.mixer());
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
            state.bakedNavGrid =
                NavGrid::bakeFromScene(scene, {-40.0, 0.0, -40.0}, {40.0, 0.0, 40.0}, 1.0, 0.45);
            state.showNavGridOverlay = true;
            state.toasts.push("NavGrid baked (80m x 80m)", 2.f, {0.22, 0.86, 0.62});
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

        // --- Pass 2: Offscreen Linear-HDR 3D Scene Viewport ---
        stats.beginFrame();
        PixelSize hostWindow{winSz.x, winSz.y};
        PixelSize hostDrawable = drawablePixels(window);
        FrameSize hostFrame = FrameSize::make(hostWindow, hostDrawable, 1.f);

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

        debugDraw.clear();
        if (inEdit) {
            if (state.showGrid)
                buildWorldGrid(debugDraw, activeCam.position);
            buildSceneHelpers(debugDraw, scene, state, picker);
            DebugOverlayFlags dbgFlags{state.showColliders,     state.showLightsOverlay,
                                       state.showAudioOverlay,  state.showProbesOverlay,
                                       state.showNavGridOverlay, state.showCameraFrustum};
            DebugVisualizer::emit(debugDraw, scene, state, dbgFlags,
                                  state.bakedNavGrid ? &(*state.bakedNavGrid) : nullptr);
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

        Antialiasing activeAa = resolveAa(state.antialiasing, maxSamples);
        hdrTarget.resize(vpFrame.scene, msaaSamples(activeAa), true);
        hdrTarget.bind();
        renderer.cleanup(8);
        renderer.projectionOverride = inEdit ? &editorCam.projection() : nullptr;
        renderer.debugDraw = inEdit ? &debugDraw : nullptr;
        renderer.render(activeCam, {}, vpFrame, 3, state.wireframe, &scene);

        stats.begin(GpuPass::Present);
        hdrTarget.resolve(scene.lighting.post.ambientOcclusion);
        GLuint vpTex = present.runToTexture(hdrTarget, vpFrame, activeProj, scene.lighting.post,
                                            activeAa == Antialiasing::Fxaa);

        // --- Pass 3: Composite Docked Studio UI + Live Viewport Texture to FBO 0 ---
        gl.BindFramebuffer(DrawFramebuffer, 0);
        glViewport(0, 0, GLsizei(hostFrame.drawable.x), GLsizei(hostFrame.drawable.y));
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.04f, 0.05f, 0.06f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        stats.begin(GpuPass::Hud);
        hud.bindExternalTexture(1, vpTex);
        hud.draw(canvas, hostFrame);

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
            previewCanvas.rect(0.f, 0.f, float(vRes.x), float(vRes.y), {0.10, 0.12, 0.16}, 1.f);
            previewUi.beginFrame(previewCanvas, pIn);
            state.uiDoc->draw(previewUi);
            previewUi.endFrame();
            hud.drawInRect(previewCanvas, vRes, dstX, dstY, dstW, dstH, hostFrame);
        }

        stats.end();
        window.display();
        stats.endFrame(dt * 1000.0);

        state.frameMs = float(stats.medianMs());
        state.fps = state.frameMs > 0.1f ? (1000.f / state.frameMs) : 60.f;
        state.drawCalls = stats.lastDrawCalls;
        state.triangles = stats.lastRenderedTriangles;

        if (options.smokeTest) {
            if (glGetError() != GL_NO_ERROR)
                throw std::runtime_error("GL error during SosEditor smoke test");
            ++smokeFrame;
            if (smokeFrame >= 60) {
                std::cout << "PASS SosEditor smoke test: 60 frames (M2 Assets + M3 Effects + M4 "
                             "Terrain/DebugVis/UiDesigner + PIE), GL_NO_ERROR\n";
                break;
            }
        }
    }

    setPieCapture(false);
    hud.clearExternalTextures();
    present.releaseOutput();
    if (!smokeTempDir.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(smokeTempDir, ec);
    }
    return 0;
}

} // namespace sos::editor
