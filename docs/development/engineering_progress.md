# SOS Engine v2.0 (`v2-filament`) — Engineering Progress Report

- **Repository:** `JSRGolu/SOS-Engine`
- **Target Branch:** `v2-filament`
- **Baseline Commit:** `61d0761` (`Update README.md`, 2026-12-20)
- **Chief Architect / Supervisor:** Gemini Neon (Extra High)
- **Development Team:** 10 Helium Medium Developers (`dev1_core_ecs` – `dev10_qa_perf_docs`)
- **Acceptance Target:** ≥ 7.5 / 10 on all 14 parameters and ≥ 7.5 / 10 overall unweighted mean.

---

## 14-Parameter Master Scorecard (Post-Phase B Evaluation)

| # | Parameter | Baseline | Post-Phase A | Post-Phase B | Target | Owner | Status & Remaining Work |
|---:|---|---:|---:|---:|---:|---|---|
| 1 | System Architecture & Modularity | 6.5 | 6.9 | **7.8** | 7.5+ | Dev 1, Dev 7, Dev 9 | Modularized `EditorPanels.cpp` (3,601 -> 245 LOC across 10 panel units) & `UiContext.cpp` (2,392 -> 449 LOC across 4 UI units); consolidated glTF on `GltfManager` + `SosCore` `extractGltfGeometry`; `add_sos_game_editor` macro. |
| 2 | Core Utilities, EnTT ECS & Scene Lifecycle | 5.0 | 6.8 | **7.6** | 7.5+ | Dev 1, Dev 8 | Unified CCW `+Y` yaw/quat, `TagComponent::active` decoupling, thread-safe `Log`, fixed-step input+`keys` edge latching, `onLateUpdate`/`onDestroy`/`onEnable`/`onDisable`, child/character interpolation; Phase D adds profiling scopes. |
| 3 | 3D Rendering, Materials & Visual Fidelity | 4.5 | 4.8 | **7.6** | 7.5+ | Dev 2 | Dirty-tracked zero-rebuild steady state, `weak_ptr` GPU caches + pruning, `Mesh+Light`, backface vs frustum culling, MikkTSpace tangents, linear/textured emissive, Bloom/Vignette/FXAA/MSAA/TAA/`renderScale`, lit shadow-receiving Toon, O(1) IBL + 3-band SH + detach-before-destroy, Terrain diagonal + branch-skipped splats, GPU `InstancedMesh`/`Particles`/`Trails`, `SkyboxComponent` override, PIE debug clear, safe glTF `pickEntity`, 3rd-person orbit `CameraRig`. |
| 4 | Asset Pipeline, glTF & Animation | 4.5 | 4.8 | **7.6** | 7.5+ | Dev 3 | Authoritative Filament `gltfio` `GltfManager` (`createInstancedAsset` template sharing, sandboxed external `.gltf` URIs, negative caching, 2-clip crossfade, bone socket `getBoneWorldTransform`, picking map), pure-`SosCore` cached `ModelLoader::extractGltfGeometry`, thread-safe LRU `AssetCache`, `ObjLoader` `map_Ns`/`map_Bump` fixes. |
| 5 | Physics & Character Controller (Jolt) | 5.0 | 7.3 | **7.8** | 7.5+ | Dev 4 | World basis/parent-local writeback, steady-state velocity/props + forces/impulses/`moveKinematic`, `CharacterVirtual` inner body + triggers + raycasts + char-vs-char + teleports + layers, glTF `Shape::Mesh`/`ConvexHull` colliders, `ContactInfo{point,normal,impulse}`, non-square terrain + holes + layers, lazy query sync. |
| 6 | 3D AI Navigation & Gameplay AI (Recast) | 3.5 | 3.8 | **7.6** | 7.5+ | Dev 5 | `NavMesh` bakes `GltfModelComponent` + `ColliderComponent` + `InstancedMeshComponent` + full-transform `TerrainComponent` honoring `visible`; logging `SosRcContext`; `dtCrowd` 128-agent leak fixed via `entityToAgent` reaping + rebake ID; `stop()`/`stoppingDistance`/`autoBrake`; `CharacterController` `wishVelocity` bridge; binary `.sosnav` save/load; `GameplayAi.hpp` FSM + Perception + WaypointPatrol. |
| 7 | Audio Engine & Spatial Sound (miniaudio) | 4.5 | 7.4 | **7.5** | 7.5+ | Dev 6 | `FadingVoice` fade/crossfade lifetimes, vendored `stb_vorbis.c` real `.ogg`, streaming music, `ma_lpf_node` DSP, real PCM peak metering (removed `-12 dB`), project-relative paths, Doppler clamp, miniaudio UBSan fix; Phase C validates spatial `.ogg` in playable game. |
| 8 | Platform Layer, Windowing & Input (SDL3) | 4.5 | 7.2 | **7.6** | 7.5+ | Dev 6, Dev 8 | macOS Metal, Linux Wayland/X11, `isMinimized()`, atomic/mutex `BlockingDialogState`, restored `InputMap` + rebinding + gamepad + `GameInput::keys`, CSV escaping, `GameHost` AA/`renderScale`/audio persistence/`argv[0]`. |
| 9 | UI System & HUD (Hybrid UI v2) | 6.5 | 7.0 | **7.8** | 7.5+ | Dev 7, Dev 2 | Eliminated slider `snprintf` format-string UB, split `UiContext.cpp` into 4 modules, fixed `FilamentHudRenderer` sRGB/clip/hollow/`overlayLayers[0]`/texture leak bugs, fixed `UiContext` double-click/unmounted-focus/popup click-through/`VStack`-in-`HStack` bugs, fixed `UiDocument` unnamed sibling keys. |
| 10 | Gameplay Scripting & Serialization | 4.0 | 6.2 | **7.7** | 7.5+ | Dev 8 | Namespaced `SOS_REGISTER_BEHAVIOR` + `defaultProperties`, `add_sos_game_editor` native C++20 PIE, `Behavior` lifecycle (`onLateUpdate`/`onDestroy`/`onEnable`/`onDisable`/`ContactInfo`), fixed dup `ScriptBehavior` & `getBool` fallback, expanded `ScriptBehavior::checkKeyPressed` + `SetVelocity`/`SetVisible`, full `nlohmann::json` atomic serializer with `"version"` check, zero `serialize()` disk writes, path sandboxing, portable `/` paths, full Phase B component parity. |
| 11 | Editor IDE & Export Workflow (SOS Studio) | 3.5 | 5.6 | **7.5** | 7.5+ | Dev 7, Dev 9 | Modularized `EditorPanels.cpp`, fixed `ProjectExporter` C++20 CMake export, `.glb` -> `GltfModelComponent` + glTF picking, all 6 missing v2 Inspectors + dynamic `BehaviorRegistry` dropdown + `ScriptComponent::properties`, removed dead v1 placebo UI, fixed RigidBody Mass/Kinematic, Gizmo CCW+World Rotate/Scale, PIE `navMesh`/`audioRoot`/`requestScene`/`requestQuit`, foliage brush Undo, Linux SDL3 dialogs; Phase C validates full game PIE + export. |
| 12 | Build System, Dependencies & CI/CD | 4.0 | 7.6 | **7.7** | 7.5+ | Dev 9 | Removed SFML, pinned Filament `v1.81.0` SHA-256, Linux Clang+`libc++`, strict `-fno-sanitize-recover=all` + scoped `-fno-sanitize=vptr` for prebuilt `-fno-rtti` Filament targets, `CMakePresets.json`, `add_sos_game_editor`, portable `/` Windows path fix; verifying 5/5 3-OS GitHub Actions CI run. |
| 13 | Testing, Security & Code Safety | 5.5 | 7.4 | **7.9** | 7.5+ | Dev 9, Dev 10, All | All 18 P0 bugs resolved; 7/7 Release CTests + 7/7 ASan+UBSan (`-fno-sanitize-recover=all`) + `SosGpuTests` + `SosEditor --smoke-test` ALL PASS with 0 compiler warnings on SOS targets; closed path-traversal, format-string UB, terrain OOB, `AssetPaths` UB, `Log`/`SdlWindow` races, miniaudio UB. |
| 14 | Documentation, Performance & Solo Readiness | 4.0 | 4.2 | **4.6** | 7.5+ | Dev 10 | Ready for **Phase C (`examples/vertical_slice/`)** and **Phase D** (frame profiling, ≥15 scopes, restored `FrameStats`, `docs/perf/baseline-v2.md`, accurate `README.md`, 4 guides). |
| — | **Overall Score (Unweighted Mean)** | **4.7** | **6.19** | **7.43** | **7.5+** | **Neon** | **Phase B Complete & Sanitizer-Verified → Launching Phase C & Phase D** |

---

## P0 Defect Register (B01–B18 — ALL 18 RESOLVED)

| ID | Area | Owner | Status | Verification Evidence |
|---|---|---|---|---|
| B01 | CI / Build (Linux & macOS Configure + SFML) | Dev 9 | **Fixed** | Linux Release+GPU & ASan+UBSan green in CI; Windows builds cleanly + portable `/` path fix landed; verifying 5/5 3-OS CI |
| B02 | Platform (`SdlWindow` macOS Metal + Linux Wayland/X11) | Dev 6 | **Fixed** | `SDL_Metal_CreateView`/`GetLayer`, Wayland `{display,surface}`, `isMinimized()` |
| B03 | Editor / Serializer (`.sosterrain` disk write in `const serialize`) | Dev 8, Dev 7 | **Fixed** | Verified in `SosSceneTests` & `SosEditorTests` |
| B04 | Export / Build (`ProjectExporter` CMake & assets) | Dev 9 | **Fixed** | Exported C++20 CMake project built end-to-end with assets & `.filamat` deployed |
| B05 | Physics / Math (Euler yaw sign & hierarchy) | Dev 1, Dev 4 | **Fixed** | Unified CCW `+Y` across `TransformComponent`/`Math`/`JoltWorld`/`GizmoController` (`SosSimulationTests`, `SosPhysicsTests`, `SosEditorTests`) |
| B06 | Physics (Dynamic `rb->velocity` & property sync) | Dev 4 | **Fixed** | Steady-state velocity/property sync + `addForce`/`addImpulse`/`moveKinematic` (`SosPhysicsTests`) |
| B07 | Physics (`CharacterVirtual` inner body, triggers, raycasts) | Dev 4 | **Fixed** | `mInnerBodyShape` + `CharacterVsCharacterCollisionSimple` + `SosCharacterContactListener` (`SosPhysicsTests`) |
| B08 | Scripting / Editor (Custom C++20 behaviors in PIE) | Dev 8, Dev 7, Dev 9 | **Fixed** | `add_sos_game_editor` CMake macro + dynamic `BehaviorRegistry` Inspector dropdown + `ScriptComponent::properties` + namespaced `SOS_REGISTER_BEHAVIOR` |
| B09 | Rendering / Assets (Dual glTF split-brain consolidation) | Dev 3, Dev 7 | **Fixed** | Authoritative Filament `gltfio` `GltfManager` (instancing, external URIs, crossfade, bone sockets, picking) + `extractGltfGeometry` wired into Jolt, NavMesh & Studio |
| B10 | Security / UI (Slider `snprintf` format-string UB) | Dev 7 | **Fixed** | Safe parser/formatter in `UiContext`/`UiDocument`, verified with `%s%s%n%x` attack test (`SosEditorTests`) |
| B11 | Security / Physics (Terrain non-square OOB, odd default, layer) | Dev 4, Dev 8 | **Fixed** | Padded square buffer, `128x128` default, `tc->layer/mask`, single-cell holes (`SosPhysicsTests`, `SosSceneTests`) |
| B12 | Editor / Physics (Inspector RigidBody Mass broken) | Dev 7 | **Fixed** | Direct `rb.mass` + `rb.inverseMass` sync + `Kinematic` option (`SosEditorTests`) |
| B13 | ECS / Scene (`TagComponent::active == false` corruption) | Dev 1, Dev 8 | **Fixed** | `find`/`destroySubtree`/`reparent`/`serialize` handle inactive entities (`SosSimulationTests`, `SosSceneTests`) |
| B14 | Audio (Fades/crossfades hard cut + missing `.ogg`) | Dev 6 | **Fixed** | `FadingVoice` retention, vendored `stb_vorbis.c`, real `.ogg` playback, real PCM metering, `ma_lpf_node`, miniaudio UBSan fix (`SosAudioTests`) |
| B15 | AI / NavMesh (128-agent leak, glTF/colliders, serialization, `stop()`) | Dev 5, Dev 8 | **Fixed** | 240-agent churn test, rebake ID, glTF/Collider/Instanced/Terrain baking, `stop()`, `CharacterController` bridge, `.sosnav` binary save/load (`SosPhysicsTests`) |
| B16 | Rendering (Per-frame rebuilds, GPU leaks, Mesh+Light, PIE debug) | Dev 2 | **Fixed** | Dirty-tracked 0-rebuild steady state, `weak_ptr` caches, `Mesh+Light`, culling, MikkTSpace, lit Toon, O(1) IBL, Instanced/Particles/Trails, PIE debug clear (`SosGpuTests`) |
| B17 | Input / GameHost (v2 regressions, >60 FPS jump drops, audio wipe) | Dev 6, Dev 1, Dev 8 | **Fixed** | `InputMap`/rebinding/gamepad/`GameInput::keys` + `Scene` fixed-step latch + `GameHost` AA/scale/audio persistence |
| B18 | Concurrency / Safety (`Log` & `SdlWindow` races, UBSan recover) | Dev 1, Dev 6, Dev 9 | **Fixed** | Mutex-serialized `Log`, atomic+mutex `BlockingDialogState`, `-fno-sanitize-recover=all`, 7/7 ASan+UBSan clean |

---

## Local Verification Results (Phase B Gate)
- **Linux Release Build (`clang++` + `libc++`, `-Wall -Wextra`):** 0 compiler warnings on all SOS targets; **7/7 CTest suites PASS** (1.32s).
- **Linux GPU Test (`xvfb-run -a ./build/SosGpuTests`):** **PASS** (90+ frames, Filament Vulkan `llvmpipe`, Zero-Rebuild + Mesh+Light + Instanced + Particles + Trails + Toon + Terrain + IBL + DebugDraw + HUD + Orbit).
- **Linux Editor Smoke Test (`xvfb-run -a ./build/SosEditor --smoke-test`):** **PASS** (60 frames).
- **Linux ASan + UBSan (`-fno-sanitize-recover=all`):** **7/7 CTest suites PASS** (3.45s, full `-fsanitize=vptr` preserved on `SosCore` & `SosEditorLib`).

## Next Priorities
1. **Phase C (`examples/vertical_slice/`):** Build the mandatory playable 3D vertical-slice game exercising all 15 required features (sculpted terrain, instanced foliage, static GLB props, rigged & animated GLB player character, `CharacterController`, Jolt physics, `JumpPad` trigger, `PatrolAgent` + `NavMesh` AI enemy, raycast interaction, spatial `.ogg` audio, `.ui.json` HUD, C++20 gameplay scripts, `.sos.json` save/load, Studio PIE target via `add_sos_game_editor`, and verified standalone C++ CMake export build & run).
2. **Phase D (Performance, Profiling & Documentation):** Add `SOS_PROFILE_FRAME()` + ≥15 `SOS_PROFILE_SCOPE_N` markers, restore CPU/GPU `FrameStats` overlay, measure & publish `docs/perf/baseline-v2.md`, mark v1 baselines as archived, update `README.md` (with compile-tested `JumpPad` snippet) & `THIRD_PARTY_NOTICES.md`, and write 4 technical guides under `docs/guides/`.
3. **Final Acceptance Gate:** Verify 5/5 3-OS GitHub Actions CI green, run independent read-only final audit across all 14 parameters (≥ 7.5/10 EVERY parameter), and produce Final Report (Sections A–G).
