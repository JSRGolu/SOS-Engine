# SOS Studio — Milestone 1 Implementation Plan

> **Design Spec:** [2026-12-14-sos-editor-m1-design.md](file:///d:/Work/Starta-Engine-Core/docs/superpowers/specs/2026-12-14-sos-editor-m1-design.md)
> **Architecture:** 100% Native SOS UI v2 (`SosCore`), zero new third-party UI libraries. `SosEditorLib` links `SosCore` only (headless-testable); `SosEditor` links `SosEditorLib` + `SosEngineLib`.

---

## Phase 1: `SosCore` Minimal Engine Upgrades (Headless)
1. **Math & Projection & CameraRig:**
   - `include/core/Math.hpp`: add `Mat4::transformVector(Vec3) const`.
   - `include/render/Projection.hpp`: append `double nearPlane = 0.08, farPlane = 1000.0;`, update `Projection::perspective(...)`, add `verticalFovDegrees()` and `focalFromFovDegrees(double)`.
   - `include/render/CameraRig.hpp`: add `void resetFollowState()`.
2. **Scene Entity ID Stability & Immediate Edit-Mode Deletion:**
   - `include/scene/Scene.hpp`, `src/scene/Scene.cpp`: add `spawnWithId(uint64_t, string, Vec3)`, `nextEntityId()`, `setNextEntityId(uint64_t)`, and `flushDestroyed()`.
3. **`SceneSerializer` Fixes & Subtree APIs:**
   - `include/scene/SceneSerializer.hpp`, `src/scene/SceneSerializer.cpp`:
     - Use `AssetPaths::utf8ToPath(path)` in `saveFile()`.
     - Parse unsigned integers losslessly into `std::uint64_t` in `JsonVal`.
     - Gate lighting & camera deserialization on `if (clearExisting)`.
     - Emit `"nextEntityId"` and add `deserialize(json, scene, clearExisting, preserveIds)`.
     - Add `serializeEntitySubtree(scene, rootId)` and `deserializeEntitySubtree(json, scene, overrideParentId, preserveIds)`.
     - Round-trip `CameraRig::{projection, pivotOffset, pullInSpeed, recoverSpeed}`, `MeshComponent::{maxDrawDistance, shadowMaxDistance}`, `ParticleEmitterComponent::{stretchFactor, rotationSpeedMin, rotationSpeedMax, localOffset}`, and `SceneLighting::planarReflectionInterval`.
4. **Headless `DebugDraw`:**
   - Add `include/render/DebugDraw.hpp` & `src/render/DebugDraw.cpp` (`depthLines`, `xrayLines`, `xrayTris`, plus `line`, `wireBox`, `quadRibbon`, `cone`, `solidCube`, `ringRibbon`, `solidQuad`).
5. **Native SOS UI v2 Editor Widgets & Dock Layout:**
   - `include/game/HudCanvas.hpp`, `src/game/HudCanvas.cpp`: add `HudItemKind::ExternalTexture`, `externalSlot`, `HudCanvas::externalTexture(...)`.
   - `include/game/UiContext.hpp`, `src/game/UiContext.cpp`: extend `UiInput` (`modShift`, `modCtrl`, `modAlt`, `mouseDoubleClick`), add `beginMenuBar`/`endMenuBar`/`beginMenu`/`endMenu`/`menuItem`, `treeNode`, `dragFloat`, `vec3Field`, `colorPicker`, and `lastItemEditStarted()`/`lastItemEditFinished()`.
   - Add `include/game/UiDockLayout.hpp` & `src/game/UiDockLayout.cpp` (resizable Studio dock splitters + min-size clamping).

## Phase 2: `SosEngineLib` GPU Upgrades (OpenGL 3.3 Core)
1. **`PresentPass` (`include/render/PresentPass.hpp`, `src/render/PresentPass.cpp`):**
   - Add `uniform int writeLumaAlpha;` in `compositeFS` (`fxaa ? 1 : 0`) so non-FXAA display textures always write `alpha = 1.0`.
   - Add `Surface displaySurface;` (freed in `~PresentPass()`, counted in `bytes()`), `runToTexture(...)`, and `releaseOutput()`.
2. **`HudOverlay` (`include/render/HudOverlay.hpp`, `src/render/HudOverlay.cpp`):**
   - Add non-owning `externalTextures` map, `bindExternalTexture(slot, handle)`, `clearExternalTextures()`.
   - Emit `ExternalTexture` via mode-2 with `flag = 0.f` (sRGB passthrough) and bottom-up V flip; unbind `GL_TEXTURE_2D` to `0` at end of `flush()`.
3. **`Renderer` (`include/render/Renderer.hpp`, `src/render/Renderer.cpp`):**
   - Add `const Projection *projectionOverride = nullptr;` (applied in `renderView()`).
   - Add `const DebugDraw *debugDraw = nullptr;`, `debugProg`, `debugVao`, `debugVbo` (freed in `~Renderer()`), drawn after Stage 6 strictly guarded by `if (!skipPlanar && debugDraw && !debugDraw->empty())`, keeping `GL_LINES` at width `1.0f`.

## Phase 3: `SosEditorLib` Headless Editor Core (`editor/`)
1. `EditorState.hpp/.cpp`: `EditorMode`, `GizmoTool`, `GizmoSpace`, `EditorState`, `EditorScene::buildDefault()`.
2. `UndoStack.hpp/.cpp`: 128-deep `UndoStack` with `savedCursor_` dirty tracking + `TransformCommand`, `EntitySnapshotCommand`, `CreateEntityCommand`, `DeleteSubtreeCommand`, `ReparentCommand`, `SceneSettingsCommand`.
3. `EditorCamera.hpp/.cpp`: Orbit (`Alt+LMB`), Pan (`MMB`), Dolly (`Wheel`), Fly-Cam (`RMB+WASD/QE`), and `F` Frame Selected.
4. `ViewportPicker.hpp/.cpp`: cached local mesh AABB + `inverseAffine()` + double-sided Möller–Trumbore + skinned/instanced bounds + screen-space icon priority.
5. `GizmoController.hpp/.cpp`: scale-invariant 3D Translate/Rotate/Scale gizmos (World/Local, Grid Snap, parent-aware local transform conversion, `DebugDraw` emission).
6. `PieController.hpp/.cpp`: `startPlay`, `togglePause`, `stepFrame`, `stopPlay` (audio stop + ID-preserving snapshot restore + `CameraRig::resetFollowState()`).
7. `EditorPanels.hpp/.cpp`: full Studio UI layout & logic (MenuBar, Toolbar, Hierarchy, Viewport overlay, Inspector for Transform/Mesh+Material/Light/Collider/RigidBody/Probe/ParticlePreset/Scene, StatusBar, Unsaved-Changes modal, Fallback Path modal).

## Phase 4: `SosEditor` Desktop Studio Executable & Platform Dialogs
1. `FileDialog.hpp` + `FileDialogWin.cpp` (`comdlg32` UTF-8/UTF-16, `OFN_NOCHANGEDIR`) + `FileDialogMac.mm` + `FileDialogFallback.cpp`.
2. `EditorApp.hpp/.cpp` & `main.cpp`: SFML + OpenGL 3.3 Core studio loop (Pass 1 UI Layout → Pass 2 Offscreen HDR Viewport Render → Pass 3 Studio FBO 0 Composite), keyboard shortcut & PIE input router, `--open <path>`, and deterministic 60-frame `--smoke-test`.
3. Update `CMakeLists.txt` with `SOS_BUILD_EDITOR`, `SosEditorLib`, `SosEditor`, and `SosEditorTests`.

## Phase 5: Verification
1. Write `tests/EditorTests.cpp` covering `UiDockLayout`, editor widgets, `Scene`/`SceneSerializer` M1 upgrades, `UndoStack`, `ViewportPicker`, `GizmoController`, `PieController`, and headless `EditorPanels`.
2. Extend `tests/GpuLifetimeTests.cpp` covering `PresentPass::runToTexture` alpha (FXAA off & on), `HudOverlay::bindExternalTexture`, `Renderer::projectionOverride`, `Renderer::debugDraw` + `!skipPlanar`, and **0 leaked GL objects**.
3. Build Release + `SosGpuTests` + `SosEditor` + `SosEditorTests` (0 warnings on new code), run `ctest --output-on-failure -C Release`, run `SosGpuTests.exe`, and run `SosEditor.exe --smoke-test`.
