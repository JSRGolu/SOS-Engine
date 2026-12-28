# SOS Engine v2.0 (`v2-filament`) — Engineering Progress Report

- **Repository:** `JSRGolu/SOS-Engine`
- **Target Branch:** `v2-filament`
- **Baseline Commit:** `61d0761` (`Update README.md`, 2026-12-20)
- **Chief Architect / Supervisor:** Gemini Neon (Extra High)
- **Development Team:** 10 Helium Medium Developers (`dev1_core_ecs` – `dev10_qa_perf_docs`)
- **Acceptance Target:** ≥ 7.5 / 10 on all 14 parameters and ≥ 7.5 / 10 overall unweighted mean.

---

## 14-Parameter Master Scorecard (Post-Phase A Evaluation)

| # | Parameter | Baseline | Post-Phase A | Target | Owner | Status & Remaining Work |
|---:|---|---:|---:|---:|---|---|
| 1 | System Architecture & Modularity | 6.5 | 6.9 | 7.5+ | Dev 1, Dev 7, Dev 9 | Dead v1 files deleted, `SosCore` dep hygiene tightened, `add_sos_game_editor` added; still need `EditorPanels`/`UiContext` split & glTF consolidation in Phase B. |
| 2 | Core Utilities, EnTT ECS & Scene Lifecycle | 5.0 | 6.8 | 7.5+ | Dev 1 | Unified CCW yaw/quat, `TagComponent::active` decoupled, thread-safe `Log`, fixed-step input edge latching, child/character interpolation, `FixedClock`/`Math` safety; Phase B/D adds profiling & ergonomics. |
| 3 | 3D Rendering, Materials & Visual Fidelity | 4.5 | 4.8 | 7.5+ | Dev 2 | `SosGpuTests` green on Linux Vulkan; Phase B addresses per-frame rebuilds, GPU leaks, `Mesh+Light`, culling, Bloom/Vignette/FXAA, lit Toon, IBL, InstancedMesh, Particles/Trails, UI SDF fixes. |
| 4 | Asset Pipeline, glTF & Animation | 4.5 | 4.8 | 7.5+ | Dev 3 | `AssetPaths` trailing-slash UB fixed; Phase B consolidates on Filament `gltfio` (`createInstancedAsset`, external `.gltf`, sockets, crossfade, geometry extraction, negative cache, Studio switch). |
| 5 | Physics & Character Controller (Jolt) | 5.0 | 7.3 | 7.5+ | Dev 4 | World basis/parent-local writeback, steady-state `rb->velocity`/props + `addForce`/`addImpulse`/`moveKinematic`, `CharacterVirtual` inner body + triggers + raycasts + char-vs-char + teleports, non-square terrain padding + layer + single-cell holes, lazy query sync, sleeping grounded, contact dedup; Phase B adds glTF Mesh/ConvexHull colliders & `ContactInfo`. |
| 6 | 3D AI Navigation & Gameplay AI (Recast) | 3.5 | 3.8 | 7.5+ | Dev 5 | `NavAgentComponent` serialized & terrain `isCellHole` aligned; Phase B adds glTF+collider baking, `dtCrowd` removal (128 leak fix), `stop()`, `.sosnav` save/load, `CharacterController` bridge, and AI helpers. |
| 7 | Audio Engine & Spatial Sound (miniaudio) | 4.5 | 7.4 | 7.5+ | Dev 6 | Fixed miniaudio UBSan, vendored `stb_vorbis.c` for real `.ogg`, `FadingVoice` retention for fades & crossfades, streaming music, `ma_lpf_node` DSP, real PCM peak metering (removed fake `-12 dB`), project-relative paths, capped headless one-shots, Doppler clamp; Phase C validates spatial `.ogg` in real game. |
| 8 | Platform Layer, Windowing & Input (SDL3) | 4.5 | 7.2 | 7.5+ | Dev 6 | macOS `SDL_Metal_CreateView`/`CAMetalLayer`, Linux X11/Wayland `{wl_display*, wl_surface*}`, `isMinimized()`, atomic/mutex `BlockingDialogState`, restored `InputMap` + rebinding + sensitivity/invertY + right-stick + gamepad UI nav + macOS Cmd + edge buffering, CSV comma escaping, `GameHost` audio persistence & `argv[0]`; Phase B/C finishes renderer AA/scale hooks & multi-OS CI verification. |
| 9 | UI System & HUD (Hybrid UI v2) | 6.5 | 7.0 | 7.5+ | Dev 7, Dev 2 | Eliminated slider `snprintf` format-string UB (`UiContext`/`UiDocument`); Phase B fixes `FilamentHudRenderer` sRGB/clip/hollow/layer0 bugs, `UiContext` double-click/popup/focus/layout bugs, and splits `UiContext.cpp`. |
| 10 | Gameplay Scripting & Serialization | 4.0 | 6.2 | 7.5+ | Dev 8 | Zero disk write in `const serialize()`, full `nlohmann::json` migration, atomic saves, path sandboxing, `"version"` check, `TagComponent::active`/`NavAgent`/`InstancedMesh`/`AudioSource` parity, `SosRuntime` `startupScene`; Phase B finishes `BehaviorRegistry` fixes, `ScriptComponent::properties` Inspector, custom C++20 PIE, `onDestroy`/`onLateUpdate`/`ContactInfo`. |
| 11 | Editor IDE & Export Workflow (SOS Studio) | 3.5 | 5.6 | 7.5+ | Dev 7, Dev 9 | Fixed `ProjectExporter` C++20 CMake export (tested end-to-end!), RigidBody Mass+Kinematic, idle 3×/frame serialization elimination, quaternion preservation, Rename/Checkbox Undo, PostFX short-circuit, Wireframe toggle, Linux SDL3 dialogs, PIE `InputMap`; Phase B splits `EditorPanels.cpp`, adds 6 missing v2 inspectors, switches `.glb` drop to `GltfModelComponent`, removes dead v1 placebo UI. |
| 12 | Build System, Dependencies & CI/CD | 4.0 | 7.6 | 7.5+ | Dev 9 | Removed SFML 2.6.2 & unused OpenGL find, pinned Filament `v1.81.0` SHA-256 + nested layout + arm64 + Linux Clang/libc++, `-fno-sanitize-recover=all`, Jolt/spdlog TSan instrumentation, Linux Release+GPU & Linux ASan+UBSan CI jobs, fixed macOS sanitizer cache, `CMakePresets.json`; awaiting 3-OS GitHub Actions run confirmation. |
| 13 | Testing, Security & Code Safety | 5.5 | 7.4 | 7.5+ | Dev 9, Dev 10, All | 7/7 Release CTests + 7/7 ASan+UBSan (`-fno-sanitize-recover=all`) + 4/4 TSan + `xvfb-run SosGpuTests` (Vulkan) ALL PASS with 0 compiler warnings on SOS targets; closed path-traversal, format-string UB, terrain OOB, `AssetPaths` UB, `Log`/`SdlWindow` races, miniaudio UB. |
| 14 | Documentation, Performance & Solo Readiness | 4.0 | 4.2 | 7.5+ | Dev 10 | Mission plan & living progress report established; Phase C builds `examples/vertical_slice/` and Phase D adds profiling, `FrameStats`, `baseline-v2.md`, accurate `README.md`, and 4 runbooks. |
| — | **Overall Score (Unweighted Mean)** | **4.7** | **6.19** | **7.5+** | **Neon** | **Phase A Complete Locally → Pushing to 3-OS CI & Starting Phase B** |

---

## P0 Defect Register (B01–B18)

| ID | Area | Owner | Status | Verification Evidence |
|---|---|---|---|---|
| B01 | CI / Build (Linux & macOS Configure + SFML) | Dev 9 | **Fixed (verifying 3-OS CI)** | Linux Clang+libc++ Release, ASan+UBSan, TSan, `SosGpuTests` green locally; pushing to GitHub Actions |
| B02 | Platform (`SdlWindow` macOS Metal + Linux Wayland/X11) | Dev 6 | **Fixed** | `SDL_Metal_CreateView`/`GetLayer`, Wayland `{display,surface}`, `isMinimized()` |
| B03 | Editor / Serializer (`.sosterrain` disk write in `const serialize`) | Dev 8, Dev 7 | **Fixed** | TDD verified in `SosSceneTests` & `SosEditorTests` |
| B04 | Export / Build (`ProjectExporter` CMake & assets) | Dev 9 | **Fixed** | Exported C++20 CMake project built end-to-end with assets & `.filamat` deployed |
| B05 | Physics / Math (Euler yaw sign & hierarchy) | Dev 1, Dev 4 | **Fixed** | Unified CCW `+Y` across `TransformComponent`/`Math`/`JoltWorld`, parent-local writebacks (`SosSimulationTests`, `SosPhysicsTests`, `SosSceneTests`) |
| B06 | Physics (Dynamic `rb->velocity` & property sync) | Dev 4 | **Fixed** | Steady-state velocity/property sync + `addForce`/`addImpulse`/`moveKinematic` (`SosPhysicsTests`) |
| B07 | Physics (`CharacterVirtual` inner body, triggers, raycasts) | Dev 4 | **Fixed** | `mInnerBodyShape` + `CharacterVsCharacterCollisionSimple` + `SosCharacterContactListener` (`SosPhysicsTests`) |
| B08 | Scripting / Editor (Custom C++20 behaviors in PIE) | Dev 8, Dev 7, Dev 9 | **In Progress (Phase B)** | `add_sos_game_editor` CMake macro landed; Phase B wires `ScriptComponent::properties` Inspector & PIE integration |
| B09 | Rendering / Assets (Dual glTF split-brain consolidation) | Dev 3, Dev 7 | **Pending (Phase B)** | Scheduled for Phase B Wave B1 |
| B10 | Security / UI (Slider `snprintf` format-string UB) | Dev 7 | **Fixed** | Safe parser/formatter in `UiContext`/`UiDocument`, verified with `%s%s%n%x` attack test (`SosEditorTests`) |
| B11 | Security / Physics (Terrain non-square OOB, odd default, layer) | Dev 4, Dev 8 | **Fixed** | Padded square buffer, `128x128` default, `tc->layer/mask`, single-cell holes (`SosPhysicsTests`, `SosSceneTests`) |
| B12 | Editor / Physics (Inspector RigidBody Mass broken) | Dev 7 | **Fixed** | Direct `rb.mass` + `rb.inverseMass` sync + `Kinematic` option (`SosEditorTests`) |
| B13 | ECS / Scene (`TagComponent::active == false` corruption) | Dev 1, Dev 8 | **Fixed** | `find`/`destroySubtree`/`reparent`/`serialize` handle inactive entities (`SosSimulationTests`, `SosSceneTests`) |
| B14 | Audio (Fades/crossfades hard cut + missing `.ogg`) | Dev 6 | **Fixed** | `FadingVoice` retention, vendored `stb_vorbis.c`, real `.ogg` playback, real PCM metering, `ma_lpf_node`, miniaudio UBSan fix (`SosAudioTests` 36 checks) |
| B15 | AI / NavMesh (128-agent leak, glTF/colliders, serialization, `stop()`) | Dev 5, Dev 8 | **Partial → Phase B** | `NavAgentComponent` serialization & `isCellHole` done; Phase B Wave B1 fixes crowd leak, glTF/colliders, `stop()`, `.sosnav` |
| B16 | Rendering (Per-frame rebuilds, GPU leaks, Mesh+Light, PIE debug) | Dev 2 | **Pending (Phase B)** | Scheduled for Phase B Wave B1 |
| B17 | Input / GameHost (v2 regressions, >60 FPS jump drops, audio wipe) | Dev 6, Dev 1 | **Fixed** | `InputMap`/rebinding/gamepad/sensitivity/edge-buffering + `Scene` fixed-step latch + `GameHost` audio persistence |
| B18 | Concurrency / Safety (`Log` & `SdlWindow` races, UBSan recover) | Dev 1, Dev 6, Dev 9 | **Fixed** | Mutex-serialized `Log`, atomic+mutex `BlockingDialogState`, `-fno-sanitize-recover=all`, 7/7 ASan+UBSan & 4/4 TSan clean |

---

## Local Verification Results (Phase A Gate)
- **Linux Release Build (`clang++` + `libc++`, `-Wall -Wextra`):** 0 compiler warnings on all SOS targets; **7/7 CTest suites PASS** (1.02s).
- **Linux GPU Test (`xvfb-run -a ./build/SosGpuTests`):** **PASS** (90 frames, Filament Vulkan `llvmpipe`, PBR + Toon + Terrain + IBL + DebugDraw + Offscreen RT + HUD + `readPixels` verification).
- **Linux ASan + UBSan (`-fno-sanitize-recover=all`):** **7/7 CTest suites PASS** (`SosDeterminism`, `SosSimulation`, `SosScenes`, `SosPhysics`, `SosAudio`, `SosEngineLink`, `SosEditor`).
- **Linux TSan (with instrumented Jolt + spdlog):** **4/4 CTest suites PASS** (`SosSimulation`, `SosPhysics`, `SosAudio`, `SosEngineLink`).

## Next Priorities
1. Push Phase A to `origin/v2-filament` and monitor 3-OS GitHub Actions CI (Windows, macOS Release/ASan/TSan, Linux Release+GPU/ASan).
2. Execute **Phase B** in parallel across isolated worktrees:
   - **Dev 2:** `FilamentRenderer` dirty-tracking, GPU leaks, `Mesh+Light`, culling, tangents, emissive, PostFX, lit Toon, IBL, `TerrainRenderer` diagonal, `InstancedMeshComponent`, `ParticleEmitterComponent` + `TrailComponent`, `FilamentHudRenderer`, `CameraRig` 3rd-person orbit.
   - **Dev 3:** Consolidate glTF on `GltfManager` (`createInstancedAsset`, `rc.gltfPath`, negative cache, bone sockets, animation crossfade, CPU collision/nav geometry extraction, `ObjLoader` fixes, `AssetCache` thread safety).
   - **Dev 5:** `NavMesh` baking for glTF + colliders + terrain transforms, `dtCrowd` removal (fix 128 leak), `stop()`, `.sosnav` save/load, `CharacterController` bridge, gameplay AI helpers.
   - **Dev 8:** `BehaviorRegistry` fixes (namespaced macro, dup attach, `getBool` fallback, `ScriptBehavior` keys, `onDestroy`/`onLateUpdate`/`ContactInfo`).
   - **Dev 7:** Studio v2 Inspector parity (6 missing components), `.glb` drop -> `GltfModelComponent`, dead v1 placebo removal, `EditorPanels.cpp` & `UiContext.cpp` modularization, UI v2 bugfixes.
