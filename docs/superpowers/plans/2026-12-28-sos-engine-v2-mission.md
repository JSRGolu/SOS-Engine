# SOS Engine v2.0 (`v2-filament`) — Autonomous Engineering Implementation Plan

> **For agentic workers:** Supervised by Gemini Neon (Extra High) with 10 specialized Helium Medium developers (`dev1_core_ecs` through `dev10_qa_perf_docs`). Follow TDD, systematic debugging, strict file ownership, and verification-before-completion on every task.

**Goal:** Transform `JSRGolu/SOS-Engine` on branch `v2-filament` from baseline `61d0761` (4.7/10) into a production-capable solo-developer 3D desktop game engine scoring **≥ 7.5/10 across all 14 parameters** (and ≥ 7.5/10 unweighted mean), validated by 3-OS CI, sanitizers, GPU tests, and a playable vertical-slice 3D game.

**Architecture:** Preserve the clean 4-layer C++20 architecture (`SosCore` headless → `SosEngineLib` Filament/SDL3/miniaudio → `SosEditorLib` → `SosEditor`/`SosRuntime`), consolidate glTF exclusively on Filament `gltfio` (`GltfManager`), fix all v1→v2 integration seams, eliminate per-frame GPU/ECS rebuild storms, modularize editor/UI god-files, enable native C++20 gameplay behaviors in Studio PIE via `add_sos_game_editor`, and validate end-to-end with `examples/vertical_slice/`.

**Tech Stack:** C++20, CMake 3.24+, Google Filament `v1.81.0` (Ubuntu 24.04 GLIBC 2.39 compatible + macOS arm64 + Windows x64), Jolt Physics `v5.2.0`, SDL3 `3.2.8`, EnTT `v3.14.0`, GLM `1.0.1`, nlohmann/json `v3.11.3`, spdlog `v1.15.0`, Recast/Detour `v1.6.0`, miniaudio + vendored `stb_vorbis`.

**Spec:** Attached `sos_engine_v2_audit_report.md` and `prompt.md`.

## Global Constraints

- Target repository & branch: `JSRGolu/SOS-Engine` on `v2-filament` (baseline commit `61d0761`). Never force-push or rewrite history.
- Final acceptance target: **≥ 7.5/10 on EVERY ONE of the 14 parameters** and **≥ 7.5/10 unweighted mean**, verified by a fresh read-only final audit.
- No placebo implementations, no fake telemetry (`-12 dB`), no stubbed advertised features, no test deletion/weakening, no sanitizer error suppression, no warning suppression.
- Scope exclusions respected: NO Lua/C# scripting VMs, NO visual scripting graphs, NO multiplayer/networking, NO mobile/web/console, NO ray tracing/custom GI, NO asset marketplace, NO multi-user collaboration.
- Platform support: Windows x64 MSVC, macOS Apple Silicon (Metal + OpenGL), Linux x64 (Clang + libc++ for Filament prebuilt ABI compatibility, X11/Wayland, OpenGL/Vulkan).
- Filament Linux ABI finding (verified on live release archives): `v1.82.0` Linux `matc` requires `GLIBC_2.43` (incompatible with Ubuntu 24.04 `GLIBC 2.39`), whereas `v1.81.0` requires `GLIBC_2.38`, extracts under `filament/`, uses `lib/arm64` on macOS, and uses `libc++` (`std::__1`) on Linux. Pin `v1.81.0` with verified SHA-256 `EXPECTED_HASH` for all desktop archives.

## Review Focus

1. **Cross-platform ABI & packaging edge cases:** Linux Clang+`libc++`, macOS ObjC++ ARC + `SDL_Metal_CreateView`, Windows MSVC `/W4 /utf-8`, and exported C++ project builds run from arbitrary working directories.
2. **Untrusted asset & scene inputs:** Path traversal (`../`, symlinks, drive letters, NUL bytes), NaN/Inf floats, malformed `.ui.json` slider format strings, non-square/odd terrains, and unsupported scene schema versions.
3. **Entity lifecycle & re-entrancy:** Inactive entities (`TagComponent::active == false`), deferred destruction during callbacks, `dtCrowd` removal on entity destruction, and Jolt body/character cleanup.
4. **Coordinate & frame-rate determinism:** Unified CCW `+Y` Euler yaw across `TransformComponent`/`Math.hpp`/`JoltWorld`, parent-child world→local writebacks, and fixed-step input edge latching at >60 FPS.
5. **GPU & audio resource lifetimes:** Zero leaks under texture/mesh churn, PIE start/stop cycles, fading-out audio voices, and headless/Xvfb GPU tests.

---

## Execution Phases & Ownership Matrix

### Phase A — Emergency Stabilization (All 18 P0 Defects + 3-OS Green CI)

- **Wave A0 — Dev 9 (`dev9_build_ci_sec`):**
  - `CMakeLists.txt`, `cmake/Dependencies.cmake`, `cmake/FilamentMaterials.cmake`, `.github/workflows/ci.yml`, `.gitignore`, `CMakePresets.json`.
  - Remove unconditional SFML 2.6.2 & `find_package(OpenGL REQUIRED)`.
  - Pin Filament `v1.81.0` with SHA-256 hashes, normalize `filament/` nested extraction, detect `lib/arm64` vs `lib/universal` vs `lib/x86_64` + ARM64 Linux support, add `-fno-sanitize-recover=all`, fix `sos_deploy_runtime_assets` font path (`CMAKE_CURRENT_FUNCTION_LIST_DIR`), export `SOS_ALL_FILAMAT` cleanly (global property / helper target), configure Linux Clang+`libc++` in CI + Linux ASan/UBSan/LSan + macOS sanitizer cache fix + `SosEditorTests` + `xvfb-run SosGpuTests`.
  - Delete 7 dead v1 source files, 6 dead headers, 2 broken Mac SFML tests, and 4 `.DS_Store` files.
  - Fix `ProjectExporter.cpp` (default `../SOS-Engine`, deploy game assets/manifest beside exe, pass `argv[0]` to `AssetPaths::resourceRoot`, propagate `executablePath` errors cleanly).
- **Wave A1 (Parallel, disjoint ownership):**
  - **Dev 1 (`dev1_core_ecs`):** Fix B05 (`TransformComponent` CCW yaw + `orientation` awareness), B13 (`TagComponent::active` decoupled from `find`/`destroySubtree`/`reparent`), B18 (`Log.cpp` thread-safe atomic/mutex logger), B17 (fixed-step input edge latching in `Scene::tick`), child & character transform interpolation, `Scene::clear()` full reset, `entities()` avoiding hot-path O(N log N) sorts where possible / cached views, `startScripts`/`fixed`/`tick` invalid-handle `continue` & UAF safety, `FixedClock` NaN guard, `Math.hpp` safe normalization, delete dead `MathInterop.hpp`/`ServiceLocator.hpp`.
  - **Dev 4 (`dev4_physics_char`):** Fix B05 (`JoltWorld` world basis/scale + parent-local writeback), B06 (steady-state dynamic `rb->velocity`/mass/friction/gravity/motion sync + `addForce`/`addImpulse`/`setLinearVelocity`/`moveKinematic`), B07 (`CharacterVirtual` `mInnerBodyShape` + `CharacterVsCharacterCollision` + `CharacterContactListener` + teleport/walkSpeed/layers), B11 (non-square terrain guard, `TerrainComponent` `PhysicsLayer::World` in `contactListener`, `TerrainAsset::setCellHole` single-cell fix without trashing 3 neighbor vertices, `TerrainAsset::loadBinary` float sanitization), remove `syncBodies()` from spatial queries, fix `overlapBox` min extents, fix `rb->grounded` when sleeping.
  - **Dev 6 (`dev6_audio_platform`):** Fix B02 (`SdlWindow.cpp` macOS `SDL_Metal_CreateView`/`CAMetalLayer` via ObjC++ `.mm` or helper, Linux X11/Wayland `{wl_display*, wl_surface*}` Filament contract, `isMinimized()`), B18 (`BlockingDialogState` `std::atomic<bool>` + mutex), B14 (`AudioEngine.cpp` `fadingOut_` voice vector for fade-outs & music crossfades, vendor `stb_vorbis.c` in `third_party/miniaudio` for `.ogg`, UTF-8 paths, project-relative audio path resolution, remove hardcoded `-12 dB` fake peak telemetry, fix `noDevice` oneShot cleanup & Doppler clamp), B17 (`SdlInput.cpp` restore `InputMap` driving movement/jump/fire/interact, `captureNextBinding` rebinding, `mouseSensitivity`/`invertLookY`/right-stick look, gamepad UI nav, macOS Cmd, fix unknown mouse button & key repeat & same-frame press/release, `SettingsCodec` safe escaping; `GameHost.cpp` fix startup audio overwrite, wire `vsync`/`frameCap`/`antialiasing`/`renderScale`/`ui.onSound`/`ev.resized`/`ev.focusLost`, pass `argv[0]`).
  - **Dev 8 (`dev8_scripting_serial`):** Fix B03 (remove `ta.saveBinary()` from `const SceneSerializer::serialize()`, save binary only in `saveFile()`), path traversal (`AssetPaths::resolveWithin()` on all serializer asset paths), B11 (default fallback terrain `128x128` even), B10/security (bounded JSON/glTF reads, uncaught `json::type_error` catch in `loadGameManifest`), `SceneSerializer` `"version"` check, `AudioSourceComponent::AttenuationModel::Linear` clamp fix, `TagComponent::active` serialization, `NavAgentComponent` & `InstancedMeshComponent` & `AudioSourceComponent::fadeInSec` serialization, migrate serializer writer from legacy `JsonVal`/locale-sensitive `ostringstream` to `nlohmann::json` + atomic temp-file write.
  - **Dev 7 (`dev7_studio_editor`):** Fix B10 (`UiDocument.cpp` + `UiContext.cpp` safe slider format validator, eliminating printf format-string UB), B12 (Inspector RigidBody `mass` + `inverseMass` sync + `Kinematic` option), B03 (eliminate redundant `serializeEntity` calls in Inspector hot path), fix `AssetPaths.hpp:136` trailing-slash `++candIt` UB (coordinate with Dev 3), fix Linux file dialogs (`FileDialogSdl.cpp` wired in `CMakeLists.txt` replacing `FileDialogFallback.cpp`).

### Phase B — Complete V2 Engine Integration (All Subsystems Working End-to-End)

- **Dev 2 (`dev2_render_filament`):**
  - `FilamentRenderer.cpp`: Eliminate per-frame renderable/light rebuild storm via dirty-state tracking (entity/mesh/material/transform/light versions); replace raw-pointer `texCache` & leaking `meshCache` with `weak_ptr` + pruning; fix `Mesh+Light` (`if (pl)` instead of `else if (pl)`); fix `doubleSided` (backface culling via material variant instead of disabling frustum culling); fix MikkTSpace/tangent frame for normal maps; fix `emissiveTexture` & linear emission; fix Bloom (`bloomOpts.highlight` vs threshold/strength), Vignette, FXAA/TAA wiring; fix PIE debug clear (`dbg == nullptr` clears debug lines); fix `SwapChain` `CONFIG_READABLE` & `pickEntity` safety.
  - Shaders & IBL: Upgrade `sos_stylized_toon.mat` to lit/shadow-receiving stylized toon (custom or lit shading model receiving shadows & point lights); fix `TerrainRenderer.cpp` quad diagonal split to match Jolt/`TerrainAsset`/`NavMesh`; fix `IblManager.cpp` O(1) intensity/rotation updates, SH irradiance bands, `equirectTex_` cleanup & skybox detach before destroy.
  - New GPU render passes: Implement `InstancedMeshComponent` GPU rendering via Filament `InstanceBuffer`; implement lean `ParticleEmitterComponent` billboard pass & `TrailComponent` ribbon pass; fix `FilamentHudRenderer.cpp` sRGB UI image flag, `GradientRect`/`Line` clip rect, hollow `Circle`/`RoundedRect`, and `overlayLayers[0]`; add true 3rd-person orbit in `CameraRig.cpp`.
- **Dev 3 (`dev3_assets_anim`):**
  - Consolidate glTF on `GltfManager` (Filament `gltfio`): add `createInstancedAsset` sharing GPU buffers/textures per `.glb` path; set `rc.gltfPath` for external `.gltf` URIs; negative-cache missing/invalid paths; eliminate `const_cast` mutation during const render (step animation in Scene/explicit update); add `getBoneWorldTransform(entityId, boneName)` socket API; add 2-clip animation crossfading (`blendToClip(clip, duration)`); add CPU triangle/bounds extraction helper (`extractGltfCollisionGeometry`) for Jolt & Recast NavMesh; fix `AssetPaths.hpp:136` trailing-slash UB; fix `ObjLoader.cpp` roughness inversion & bump handling; wire `AssetCache` thread-safety + `ktx2` support; retire obsolete `SkinnedMeshComponent`/`GltfLoader` runtime path cleanly after Studio migration.
- **Dev 5 (`dev5_ai_nav`):**
  - `NavMesh.cpp`: Bake `GltfModelComponent` (via Dev 3's geometry extractor) + `ColliderComponent` (Box/Sphere/Capsule/Hull/Mesh) + `TerrainComponent` (respecting full world transform) + respect `visible` flags; guard `cellSize <= 0` / `cellHeight <= 0`; log Recast errors cleanly; fix `dtCrowd` agent removal via `entityToAgent` (zero 128-agent leak) & handle rebake resetting stale indices; fix `stop()` calling `resetMoveTarget()`; avoid re-requesting identical target every tick; skip inactive entities; bridge `NavAgentComponent` cleanly with `CharacterControllerComponent`; implement `.sosnav` binary save/load with version header; add a lean C++20 gameplay AI helper (`PatrolAgent` + state machine / LOS perception check).
- **Dev 7 (`dev7_studio_editor`):**
  - Switch `AssetActions::spawnModelAsset` to spawn `GltfModelComponent` for `.glb`/`.gltf`; add Inspector UI for all 6 missing v2 components (`GltfModelComponent` + clip selector/playback, `CharacterControllerComponent`, `NavAgentComponent`, `ScriptComponent::properties`, Toon/ClearCoat material props, HDRI/IBL lighting); remove dead v1 placebo UI (ReflectionProbe, fake `-12 dB` meter, dead reverb/relief/clouds controls); fix quaternion preservation in Transform inspector, Rename/Checkbox Undo, `SSR || Vignette || TAA || DoF` short-circuit, `View -> Wireframe`, PIE `InputMap` & `requestScene`/`requestQuit` & `navMesh` preservation, and Linux SDL3 dialogs; modularize `EditorPanels.cpp` (split into `HierarchyPanel.cpp`, `InspectorPanel.cpp`, `ViewportPanel.cpp`, `AssetBrowserPanel.cpp`, `TerrainPanel.cpp`, `UiDesignerPanel.cpp`, `SceneSettingsPanel.cpp`) and `UiContext.cpp` (split into `UiLayout.cpp`, `UiWidgets.cpp`, `UiTextInput.cpp`); fix `UiContext` double-click, unmounted focused `textInput`, popup Z-order click-through, `VStack`/`Grid` in `HStack`, and `UiDocument` unnamed keys.
- **Dev 8 (`dev8_scripting_serial`):**
  - Add `add_sos_game_editor(<TargetName> SOURCES ...)` CMake macro (coordinated with Dev 9) so custom C++20 game behaviors compile and run natively inside Studio PIE!
  - Fix `BehaviorRegistry`: namespaced `SOS_REGISTER_BEHAVIOR` + force-link safety, duplicate `ScriptBehavior` attachment when `behaviorId == ""`, `PropertyBag::getBool` fallback, `ScriptBehavior::checkKeyPressed` (`F`, `Enter`, `Escape`, `1`..`9`), add `onDestroy()`/`onLateUpdate()` + `ContactInfo` payload in collision callbacks; fix `runtime/main.cpp` `GameManifest::startupScene` selection & `DataDrivenScene` error reporting.

### Phase C — Real Game Validation (`examples/vertical_slice/`)

- **Dev 10 (`dev10_qa_perf_docs`)** with integration support from Devs 2/3/4/5/6/7/8/9:
  - Create `examples/vertical_slice/` — a complete, buildable, playable 3D game exercising ALL 15 required features: sculpted terrain, instanced foliage, static GLB props, rigged animated GLB player character (generated procedurally via a tiny reproducible Python/C++ GLB generator script so assets are self-contained, tiny, and valid glTF 2.0!), `CharacterController`, Jolt physics, `JumpPad` trigger, `PatrolAgent` + `NavMesh` AI enemy, raycast interaction, spatial `.ogg` audio (real valid Ogg Vorbis file!), `.ui.json` HUD, custom C++20 gameplay scripts, `.sos.json` scene save/load, Studio PIE target (`VerticalSliceEditor` via `add_sos_game_editor`), and verified standalone C++ CMake export build + run (`--smoke-test` + visual screenshot capture under `xvfb-run`).

### Phase D — Performance, Documentation, Polish & Independent Final Audit

- **Dev 10 + Dev 1 + Dev 2:**
  - Add `SOS_PROFILE_FRAME()` and ≥15 meaningful `SOS_PROFILE_SCOPE_N` markers across `GameHost`, `Scene`, `FilamentRenderer`, `GltfManager`, `TerrainRenderer`, `JoltWorld`, `NavMesh`, `AudioEngine`, `EditorApp`.
  - Restore real CPU/GPU `FrameStats` (frame ms, draw calls, triangle counts, entity counts, physics ms, render ms, audio active voices).
  - Run v2 benchmarks on Linux and write `docs/perf/baseline-v2.md`; archive stale v1 baselines cleanly with clear header noting v1 OpenGL legacy status.
  - Rewrite inaccurate `README.md` sections, compile-and-test the `JumpPad` example, and author concise runbooks:
    - `docs/guides/blender_to_sos_gltf.md`
    - `docs/guides/materials_and_shaders.md`
    - `docs/guides/game_project_workflow.md`
    - `docs/guides/architecture_and_threading.md`
- **Final Verification Gate (Neon + independent read-only research audit):**
  - Push to `v2-filament`, verify ALL GitHub Actions jobs pass (Windows, Linux, macOS Release, macOS Sanitizers, Linux Sanitizers, GPU smoke test).
  - Dispatch an independent read-only audit (`research` subagent) to evaluate all 14 parameters strictly against source, tests, CI, and vertical slice.
  - Fix any parameter below 7.5/10 until every single parameter independently achieves ≥ 7.5/10.
