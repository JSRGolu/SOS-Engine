# Engine Architecture, Determinism & Threading Model

SOS Engine v2 enforces strict library layering, deterministic fixed-timestep simulation, unified right-handed coordinates, and explicit thread boundaries.

---

## 1. Four-Layer CMake Target Architecture

```text
  ┌─────────────────────────────────────────────────────────────────────┐
  │ Executables: SosEditor | SosRuntime | User Games | 7+1 Test Suites  │
  └───────────────▲───────────────────────▲─────────────────────────────┘
                  │                       │
        ┌─────────┴──────────┐  ┌─────────┴──────────┐
        │   SosEditorLib     │  │    SosEngineLib    │  (GPU / Window / Audio)
        │  (Headless IDE)    │  │ Filament, SDL3,    │
        │  Undo, Gizmo, PIE, │  │ GltfIO, IBL,       │
        │  Workspace, Panels │  │ miniaudio          │
        └─────────┬──────────┘  └─────────┬──────────┘
                  │                       │
                  └───────────┬───────────┘
                              ▼
                  ┌───────────────────────┐
                  │       SosCore         │  (100% Headless C++20)
                  │ EnTT, Jolt, Recast,   │
                  │ GLM, JSON, spdlog     │
                  └───────────────────────┘
```

- **`SosCore` (`STATIC`):** Zero GPU, windowing, or audio-device dependencies. Owns `Scene`, `Entity`, `BehaviorRegistry`, `FixedClock`, `JoltWorld`, `NavMesh`, `TerrainAsset`, `SceneSerializer`, `DataDrivenScene`, `UiContext`/`UiDocument`, `ModelLoader`/`TextureLoader`/`FontLoader`, `ProceduralWorld`, `Log`, `FrameProfiler`, and `FrameStats`. All 6 core CTest suites (`SosDeterminism`, `SosSimulation`, `SosScenes`, `SosPhysics`, `SosEngineLink` partially, plus `SosEditor` via `SosEditorLib`) compile and run headlessly in CI without a display.
- **`SosEngineLib` (`STATIC`):** Adds `GameHost`, `SdlWindow`, `SdlInput`, `FilamentRenderer`, `FilamentHudRenderer`, `GltfManager`, `IblManager`, `TerrainRenderer`, `DebugRenderer`, and `AudioEngine`. Depends on `SosMaterials` (compiled `.filamat` shader packages).
- **`SosEditorLib` (`STATIC`):** Links **only `SosCore`** so Studio state, undo commands, gizmos, PIE snapshots, workspace I/O, project export, and panels can be unit-tested headlessly in `SosEditorTests`.
- **Executables:** `SosEditor` (or custom `add_sos_game_editor(...)` targets), `SosRuntime`, user games, and `SosGpuTests`.

---

## 2. Coordinate System & Transform Conventions

SOS Engine uses a single unified coordinate convention across math, rendering, physics, navigation, and gizmos:

- **Handedness:** Right-handed Cartesian (`+X` right, `+Y` up, **`-Z` forward**).
- **Winding:** Counter-clockwise (`CCW`) front faces.
- **Rotations:** Positive yaw rotates **counter-clockwise around `+Y`** (`quatFromAxisAngle({0, 1, 0}, yaw)`), matching `TransformComponent::forward()`, `Camera`, `JoltWorld`, `NavMesh`, and `GizmoController`.
- **Hierarchy Caching:** `Scene::worldTransform(entity, interpolated)` caches `worldMatrix` and `worldVersion` per `TransformComponent`, lazily recomputing dirty subtrees.

---

## 3. Fixed-Timestep Simulation & Determinism

`Scene::tick(double dt, const GameInput &frame)` drives simulation cleanly across arbitrary monitor refresh rates:

1. **Frame Clamp & `FixedClock`:** `dt` is clamped to `[0, 0.2]` s (at most twelve **60 Hz** steps of `FixedClock::step = 1.0 / 60.0` per rendered frame).
2. **Input Edge Latching:** Pressed/released edges (`jump`, `fire`, `interact`, `mouseLeft/Right/Middle`, `actions`, `keys`) are latched into `latchedFixedInput_`, delivered once on the **first** fixed substep of the frame, and cleared before any additional substeps—preventing dropped inputs at `> 60 Hz` and duplicate triggers at `< 60 Hz`.
3. **Simulation Order per `Scene::tick`:**
   - Dispatch `onEnable`/`onDisable` transitions and `onStart()` for newly spawned behaviors.
   - Advance `ProceduralWorld` chunk streaming (`onUpdate(dt)` on `Scene` and active `Behavior`s).
   - Run `FixedClock::advance(...)` → `Scene::fixed(1/60)`:
     1. `TransformComponent::snapshot()` on `RigidBody` / `CharacterController` / `NavAgent` entities.
     2. `Behavior::onFixedUpdate(1/60)`.
     3. `NavMesh::updateCrowd(1/60, scene)` (steers `dtCrowd` and writes `CharacterControllerComponent::wishVelocity` or transforms).
     4. `JoltWorld::step(1/60, scene)` (updates `CharacterVirtual`, steps `JPH::PhysicsSystem`, writes back transforms, drains & dispatches `onCollision*` / `onTrigger*`).
   - Run `Behavior::onLateUpdate(dt)` (camera rigs, bone attachments).
   - Step deterministic CPU `ParticleEmitterComponent` and `TrailComponent` state.
   - Update `CameraRig::follow` with interpolated target world transform (`clock.alpha()`).
   - `compactDead()` destroys entities marked `PendingDestroyComponent` safely outside active dispatch scopes.

---

## 4. Thread-Safety Rules & Synchronization

| Thread / Subsystem | Allowed Operations | Synchronization Mechanism |
|---|---|---|
| **Main Thread** | `Scene`, `Entity`, `Behavior`, `NavMesh`, `UiContext`, `SdlWindow`, `SdlInput`, `FilamentRenderer` (`GltfManager`, `TerrainRenderer`, `IblManager`, `FilamentHudRenderer`) | Single-threaded owner; Filament `Engine` and EnTT `registry` must never be mutated concurrently from worker threads. |
| **Jolt Worker Threads** (`JPH::JobSystemThreadPool`) | Internal broad/narrow-phase solving during `PhysicsSystem::Update`; `SosContactListener` & `SosCharacterContactListener` callbacks | Listeners lock internal `std::mutex` to validate layers and queue `RawContactEvent` / `UuidPair`; `JoltWorld::step` drains and dispatches gameplay `Behavior` callbacks strictly on the **main thread** after `Update()` returns. |
| **miniaudio Audio Thread** (`onAudioProcess`) | Real-time PCM mixing and peak metering | Lock-free and allocation-free; publishes `peakLinear` via `std::atomic<float>` (`std::memory_order_relaxed`) read on the main thread by `AudioEngine::telemetry()`. |
| **PCG Chunk Workers** (`ChunkStreamer`) | Async procedural chunk generation (`Compositor::build`) | Publishes completed `ChunkData` under bounded frame budgets to `WorldState` on main-thread `update()`. |
| **Cross-Thread Utilities** | `Log`, `AssetCache`, `EventQueue`, `FrameProfiler`, `BlockingDialogState` | Protected by dedicated `std::mutex` locks (and atomic flags in `BlockingDialogState` / `PickState` callbacks). |

> **Built-in Profiler (`include/core/Profile.hpp`):** `SOS_PROFILE_FRAME()` and `SOS_PROFILE_SCOPE_N(name)` route to **Tracy** when `-DSOS_ENABLE_TRACY=ON`, or to the thread-safe, steady-state zero-allocation `sos::FrameProfiler` singleton when Tracy is off—feeding live subsystem CPU timings directly to `FrameStats` (`F3` in `GameHost` and the toolbar/status bar in `SosEditor`).
