# SOS Engine v2.0 Performance Baseline (`v2-filament`)

**Captured:** 2026-12-28  
**Environment:** Linux x64 (`Ubuntu 24.04.5 LTS`, kernel `6.18.65`)  
**CPU / RAM:** `Intel(R) Xeon(R) CPU @ 2.30GHz` (4 vCPUs), 15 GiB RAM  
**Compiler / Toolchain:** `clang++ 18.1.3` (`-stdlib=libc++ -O3 -DNDEBUG`, Ninja, CMake `3.28.3`)  
**Graphics / Audio Stack:** Google Filament `v1.81.0` (`Vulkan` on **Mesa `llvmpipe 25.2.8` / LLVM 20.1.2** software rasterizer under `xvfb-run`), Jolt Physics `v5.2.0`, Recast/Detour `v1.6.0`, `miniaudio v0.11.21` + `stb_vorbis v1.25` (headless `noDevice` mode)

> [!NOTE]
> All GPU tests and Studio smoke runs on this headless CI/VM environment execute on **Mesa `llvmpipe` (CPU software Vulkan)** rather than discrete GPU hardware. CPU simulation, Jolt, Recast/Detour, serialization, and `FrameProfiler` timings reflect native host CPU performance; wall-clock GPU render times reflect software rasterization + shader JIT warmup.

---

## 1. Headless CTest Suites (7/7 Pass)

**Command:**
```sh
ctest --test-dir build --output-on-failure
```

| Suite | Status | Wall Time (s) | Scope |
|---|---|---:|---|
| `SosDeterminism` | PASS | 0.33 | PCG determinism, `FixedClock`, `FrameProfiler`, `FrameStatsTracker`, verbatim `README` `JumpPad` |
| `SosSimulation` | PASS | 0.10 | `ChunkStreamer` budgets, physics stability, `ObjectPool` / `EventQueue` stress |
| `SosScenes` | PASS | 0.17 | EnTT lifecycle, O(1) UUID lookup, hierarchies, OBJ/glTF/texture/font loaders, `UiContext`, `SceneSerializer` |
| `SosPhysics` | PASS | 0.26 | Jolt rigid bodies, `CharacterVirtual`, 1:1 `TerrainAsset` `HeightFieldShape`, spatial queries |
| `SosAudio` | PASS | 0.02 | `miniaudio` + `stb_vorbis` headless `noDevice`, `.ogg`/`.wav`, 5 buses, `ma_lpf_node`, PCM metering |
| `SosEngineLink` | PASS | 0.13 | `SosEngineLib` ABI/link hygiene, `GameHost`/`FrameSize` checks |
| `SosEditor` | PASS | 0.19 | Undo/Redo, gizmos, PIE snapshot round-trip, `.sosproj`, Terrain brushes, UI Designer, `ProjectExporter` |
| **Total (7/7)** | **100% PASS** | **1.19** | Zero GPU or display server required |

---

## 2. GPU Lifetime & Editor Smoke Tests (`xvfb-run` + Mesa `llvmpipe` Vulkan)

| Target | Command | Frames | Steady-State Rebuilds | Wall Time (s) | Avg Wall ms / Frame | Notes |
|---|---|---:|---:|---:|---:|---|
| `SosGpuTests` (Vulkan) | `xvfb-run -a ./build/SosGpuTests` | 90+ (100+ passes) | **0** | 72.067 | ~720.7 | `800x600`; verifies PBR, Toon, Wireframe, Solid, LookDev, 64×64 Terrain, 50 `InstancedMesh` instances, Particles, Trails, IBL, DebugDraw, offscreen `RenderTarget`, and `Roboto` TrueType `readPixels` (`brightText=926`, `top=(0,85,215)`, `bot=(203,1,34)`) |
| `SosGpuTests` (OpenGL) | `xvfb-run -a ./build/SosGpuTests --gl` | — | — | 0.268 | — | `GLXBadFBConfig` under default `Xvfb` GLX (headless `Xvfb` lacks matching GLX FBConfig; Vulkan `llvmpipe` is the supported Linux headless GPU CI backend) |
| `SosEditor` Smoke | `xvfb-run -a ./build/SosEditor --smoke-test` | 60 | — | 18.605 | 310.08 | `1440x900` Vulkan `llvmpipe`; exercises workspace creation, prefab/material instantiation, TimeOfDay, Particles/Trails, Terrain brush sculpt + auto-paint, debug overlays, UI Designer, and PIE start/pause/step/stop |

---

## 3. Subsystem CPU & Memory Microbenchmarks (`FrameProfiler`-Measured)

Measured using `sos::FrameProfiler` (`SOS_PROFILE_FRAME()` + `SOS_PROFILE_SCOPE_N`) and `std::chrono::steady_clock` on Release (`-O3 -DNDEBUG`) builds (`10` warmup iterations followed by `120` measured ticks for ECS/Jolt/Crowd, `10` iterations for `SceneSerializer`, `30` frames for `GltfManager`):

### 3.1 Simulation, Physics, Navigation & Serialization (Headless `SosCore`)

| Benchmark | Workload | Avg (ms) | P95 (ms) | Breakdown / Notes |
|---|---|---:|---:|---|
| **1,000-Entity ECS Tick** | 1,000 active entities (`MeshComponent` + `Spinner` behavior) via `Scene::tick` + `updateWorldTransforms` | **1.007** | **1.160** | `Scene::fixed`: `0.552 ms` · `Scene::lateUpdate`: `0.086 ms` · `Scene::updateWorldTransforms`: `0.066 ms` |
| **200-Body Jolt Physics** | 200 dynamic `RigidBodyComponent` + `ColliderComponent` boxes colliding on static floor (`JoltWorld::step` at 60 Hz) | **1.259** | **1.835** | Multi-threaded `JPH::JobSystemThreadPool` (3 worker threads on 4-core host) |
| **128×128 Terrain + NavMesh Bake** | 128×128 sculpted `TerrainAsset` (`1.0 m` cells) → `NavMesh::bakeFromScene` | **70.792** | — | Single-shot Recast voxelization + Detour BV-tree build |
| **64-Agent Detour Crowd** | 64 `NavAgentComponent` entities steering across 128×128 NavMesh (`NavMesh::updateCrowd` at 60 Hz) | **0.472** | **0.555** | Includes corridor updates, local avoidance & velocity writeback |
| **`SceneSerializer` (250 Entities + 128×128 Terrain)** | Serialize / deserialize `734.783 KB` `.sos.json` scene (`Mesh`, `Material`, `Collider`, `RigidBody`, `PointLight`, `Script`, `Terrain`) | **14.772** *(ser)* / **17.331** *(deser)* | — | Disk round-trip: `saveFile` `16.633 ms` · `loadFile` `17.752 ms` |

### 3.2 `GltfManager` Template Instancing (`SosEngineLib`, Vulkan `llvmpipe`, `640×360` Offscreen)

| Metric | Measured Value | Notes |
|---|---:|---|
| Workload | 50 `GltfModelComponent` entities sharing 1 `.glb` cube template | Single `FilamentAsset` template + 50 pooled `FilamentInstance`s |
| Cold Frame (`renderScene` #0) | `3,413.022 ms` | Dominated by first-frame Vulkan `llvmpipe` ubershader/IBL pipeline compilation (`GltfManager::syncAndAnimate`: `2.864 ms`) |
| Steady-State `GltfManager::syncAndAnimate` (50 instances) | **0.321 ms** avg | Zero-rebuild steady state (`rebuilds = 0`) |
| Steady-State `Filament::renderScene` (50 instances) | **0.369 ms** avg | `50` draw calls, `600` triangles, `rebuilds = 0` |
| Process RSS (`VmRSS`) | `114,860 KB` → `142,132 KB` (**+27,272 KB** / ~26.6 MB) | Total RSS delta across Filament engine/ubershader initialization + 1 template + 50 active instances |

---

## 4. Reproduction Commands

1. **Configure & Build Release (`clang++` + `libc++` + Ninja):**
   ```sh
   cmake --preset linux-clang-release
   cmake --build --preset linux-clang-release --parallel
   cmake --build build-linux-release --target SosGpuTests --parallel
   ```
2. **Run Headless CTest Suites & GPU/Editor Smoke Tests:**
   ```sh
   ctest --test-dir build-linux-release --output-on-failure
   xvfb-run -a ./build-linux-release/SosGpuTests
   xvfb-run -a ./build-linux-release/SosEditor --smoke-test
   ```
3. **Inspect Live Frame & Subsystem Timings in Any App:**
   - Run any `GameHost` app and press **`F3`** to toggle the `FrameStats` overlay (`FPS`, `Frame ms (avg)`, `CPU Sim/Phys/Nav/Render/UI ms`, `GPU Draws/Tris/Entities/Rebuilds/Inst/VFX`, and `Audio Voices/Peak dB`).
   - Or query `sos::FrameProfiler::instance().lastFrameScopes()` / `scopeMs("...")` directly in C++20 benchmarks.
