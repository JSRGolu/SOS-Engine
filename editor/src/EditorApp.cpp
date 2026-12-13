#include "EditorApp.hpp"
#include "audio/AudioDevice.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorPanels.hpp"
#include "editor/EditorState.hpp"
#include "editor/FileDialog.hpp"
#include "editor/GizmoController.hpp"
#include "editor/PieController.hpp"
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
#include <SFML/Window/Clipboard.hpp>
#include <SFML/Window/Event.hpp>
#include <SFML/Window/Keyboard.hpp>
#include <SFML/Window/Mouse.hpp>
#include <SFML/Window/Window.hpp>
#include <algorithm>
#include <cmath>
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
    for (const auto &ep : scene.entities()) {
        if (!ep->active())
            continue;
        const Entity &e = *ep;
        WorldTransform wt = scene.worldTransform(e, false);
        const bool sel = (e.id == state.selectedId);

        if (e.pointLight) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : e.pointLight->color;
            dbg.wireDiamond(wt.position, 0.28, col, 0.92f, sel);
            if (sel) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, e.pointLight->range, 32, col,
                               0.45f, false);
            }
        }
        if (e.reflectionProbe) {
            Vec3 col = sel ? Vec3{1.0, 0.92, 0.35} : Vec3{0.35, 0.85, 0.96};
            dbg.wireDiamond(wt.position, 0.32, col, 0.92f, sel);
            if (sel) {
                dbg.wireCircle(wt.position, {1, 0, 0}, {0, 0, 1}, e.reflectionProbe->radius, 32,
                               col, 0.40f, false);
            }
        }
        if (sel && e.mesh && e.mesh->asset && !e.mesh->asset->empty()) {
            auto [lo, hi] = picker.meshLocalBounds(*e.mesh->asset);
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
    DebugDraw debugDraw;

    scene.audio.attach(&audioDevice.mixer());
    if (!options.openScenePath.empty()) {
        auto res = SceneSerializer::loadFile(options.openScenePath, scene, true);
        if (res.ok) {
            state.currentScenePath = options.openScenePath;
            state.toasts.push("Opened " + options.openScenePath);
        } else {
            scene.buildDefault();
            state.toasts.push("Failed to open scene; loaded default", 4.f, {0.92, 0.30, 0.24});
        }
    } else {
        scene.buildDefault();
    }
    undo.clear();
    undo.markSaved();

    auto updateWindowTitle = [&]() {
        std::string name =
            state.currentScenePath.empty() ? "Untitled Scene" : state.currentScenePath;
        window.setTitle("SOS Studio  -  " + name + (undo.isDirty() ? " *" : ""));
    };
    updateWindowTitle();

    auto performSave = [&](const std::string &path) -> bool {
        if (path.empty())
            return false;
        if (SceneSerializer::saveFile(path, scene)) {
            state.currentScenePath = path;
            undo.markSaved();
            state.toasts.push("Saved " + path, 2.5f, {0.22, 0.86, 0.62});
            updateWindowTitle();
            return true;
        }
        state.toasts.push("Save failed: " + path, 4.f, {0.90, 0.26, 0.24});
        return false;
    };

    auto openSaveAs = [&]() {
        auto dlg = showSaveSceneDialog(state.currentScenePath);
        if (dlg.supported) {
            if (dlg.path)
                performSave(*dlg.path);
        } else {
            state.pathModalOpen = true;
            state.pathModalIsSave = true;
            state.pathModalBuffer =
                state.currentScenePath.empty() ? "scene.sos.json" : state.currentScenePath;
        }
    };

    auto openLoadDialog = [&]() {
        auto dlg = showOpenSceneDialog(state.currentScenePath);
        if (dlg.supported) {
            if (dlg.path) {
                auto res = SceneSerializer::loadFile(*dlg.path, scene, true);
                if (res.ok) {
                    state.currentScenePath = *dlg.path;
                    state.selectedId = 0;
                    undo.clear();
                    undo.markSaved();
                    state.toasts.push("Loaded " + *dlg.path, 2.5f, {0.22, 0.86, 0.62});
                    updateWindowTitle();
                } else {
                    state.toasts.push("Open failed: " + res.error, 4.f, {0.90, 0.26, 0.24});
                }
            }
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
            updateWindowTitle();
        } else if (pa == EditorState::PendingAction::OpenScene) {
            openLoadDialog();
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
    UiRect prevVpRect{275.f, 66.f, 830.f, 810.f};
    FrameSize prevVpFrame = FrameSize::make({830, 810}, {830, 810}, 1.f);
    unsigned smokeFrame = 0;

    while (running && window.isOpen()) {
        double dt = frameClock.restart().asSeconds();
        if (options.smokeTest)
            dt = 1.0 / 60.0;
        dt = std::clamp(dt, 1e-4, 0.1);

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

        // Smoke-test choreography (60 deterministic frames exercising Edit, resize, and PIE)
        if (options.smokeTest) {
            if (smokeFrame == 15) {
                state.dock.leftWidth = 310.f;
                state.dock.rightWidth = 360.f;
            } else if (smokeFrame == 25) {
                keyPlayToggle = true; // Enter PIE Playing
            } else if (smokeFrame == 40) {
                keyPauseToggle = true; // Pause PIE
            } else if (smokeFrame == 45) {
                pie.stepFrame(scene, state);
            } else if (smokeFrame == 50) {
                keyPlayToggle = true; // Stop PIE & restore snapshot
            }
        }

        const bool uiWantsKey = ui.wantCaptureKeyboard() || ui.hasActiveModal();
        const bool uiWantsMouse = ui.wantsMouseAt(uiIn.mouseX, uiIn.mouseY);
        const bool inViewport = prevVpRect.contains(uiIn.mouseX, uiIn.mouseY);

        if (escapeRaw && pieMouseCaptured)
            setPieCapture(false);

        // --- Edit Mode viewport navigation, gizmos & picking ---
        if (state.mode == EditorMode::Edit && !ui.hasActiveModal()) {
            double vpLocalX = double(uiIn.mouseX - prevVpRect.x);
            double vpLocalY = double(uiIn.mouseY - prevVpRect.y);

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
            } else if (inViewport && !uiWantsMouse) {
                gizmo.hitTest(scene, state, editorCam, vpLocalX, vpLocalY, prevVpFrame);
                if (uiIn.mousePressed && !uiIn.modAlt) {
                    if (!gizmo.beginDrag(scene, state, editorCam, vpLocalX, vpLocalY, prevVpFrame)) {
                        auto hit = picker.pick(scene, editorCam, vpLocalX, vpLocalY, prevVpFrame);
                        state.selectedId = hit.entityId;
                    }
                }
                // Camera controls (RMB FlyCam, Alt+LMB Orbit, MMB Pan, Wheel Dolly)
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

        // --- Pass 1: Native SOS UI v2 Layout (captures exact current-frame vpRect) ---
        state.toasts.update(float(dt));
        HudCanvas canvas;
        ui.beginFrame(canvas, uiIn);
        auto actions = panels.draw(ui, scene, state, undo, editorCam);
        ui.endFrame();

        // Dispatch shortcuts (suppressed when keyboard is captured by a text field or RMB FlyCam)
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
                EditorPanels::duplicateEntity(scene, undo, state, state.selectedId);
            if (keyDel && state.selectedId)
                EditorPanels::deleteEntity(scene, undo, state, state.selectedId);
            if (keyToolQ) state.tool = GizmoTool::Select;
            if (keyToolW) state.tool = GizmoTool::Translate;
            if (keyToolE) state.tool = GizmoTool::Rotate;
            if (keyToolR) state.tool = GizmoTool::Scale;
            if (keyToggleSpace)
                state.space = (state.space == GizmoSpace::World) ? GizmoSpace::Local : GizmoSpace::World;
            if (keyToggleSnap) state.snapEnabled = !state.snapEnabled;
            if (keyFocus && state.selectedId) actions.requestFocusSelected = true;
        }
        if (!uiWantsKey) {
            if (keyPlayToggle) actions.requestPlayToggle = true;
            if (keyPauseToggle) actions.requestPauseToggle = true;
        }

        // Handle panel & shortcut actions
        if (actions.requestNew) requestGuarded(EditorState::PendingAction::NewScene);
        if (actions.requestOpen) requestGuarded(EditorState::PendingAction::OpenScene);
        if (actions.requestSave) {
            if (state.currentScenePath.empty()) openSaveAs();
            else performSave(state.currentScenePath);
        }
        if (actions.requestSaveAs) openSaveAs();
        if (actions.requestExit) requestGuarded(EditorState::PendingAction::ExitApp);

        if (actions.unsavedSaveAndContinue) {
            bool saved = state.currentScenePath.empty()
                             ? false
                             : performSave(state.currentScenePath);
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
            if (actions.pathModalIsSave) {
                performSave(actions.pathModalValue);
            } else {
                auto res = SceneSerializer::loadFile(actions.pathModalValue, scene, true);
                if (res.ok) {
                    state.currentScenePath = actions.pathModalValue;
                    state.selectedId = 0;
                    undo.clear();
                    undo.markSaved();
                    updateWindowTitle();
                } else {
                    state.toasts.push("Open failed: " + res.error, 4.f, {0.90, 0.26, 0.24});
                }
            }
        }

        if (actions.requestPlayToggle) {
            if (state.mode == EditorMode::Edit) {
                gizmo.cancelDrag(scene);
                pie.startPlay(scene, state);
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

        // --- Pass 2: Offscreen Linear-HDR 3D Scene Viewport at EXACT current-frame dock.center ---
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
                std::cout << "PASS SosEditor smoke test: 60 frames (Edit + Dock Resize + PIE "
                             "Play/Pause/Step/Stop), GL_NO_ERROR\n";
                break;
            }
        }
    }

    setPieCapture(false);
    hud.clearExternalTextures();
    present.releaseOutput();
    return 0;
}

} // namespace sos::editor
