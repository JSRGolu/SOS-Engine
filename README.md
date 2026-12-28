# SOS Engine v2.0 (`v2-filament`)

**SOS Engine** is a cross-platform **C++20** 3D game engine and desktop studio IDE (**SOS Studio**) targeting **Windows**, **macOS**, and **Linux**.

Version 2 replaces legacy custom rendering, physics, audio, and navigation backends with an open-source, production-tested stack while keeping a clean C++20 gameplay API and a 100% native editor:

| Layer | Technology | Pinned Version | Notes |
| --- | --- | --- | --- |
| **3D Rendering & glTF** | **Google Filament** (`filament`, `gltfio`, `iblprefilter`, `matc`) | `v1.81.0` | Vulkan (Win/Linux), Metal (macOS), OpenGL fallback; PBR, ClearCoat, Stylized Toon, 4-layer Terrain, SDF UI, AgX/ACES, Bloom, GTAO, SSR, DoF, TAA |
| **Physics** | **Jolt Physics** | `v5.2.0` | Rigid bodies, box/sphere/capsule/hull/mesh colliders, `CharacterVirtual`, 1:1 `TerrainAsset` `HeightFieldShape`, spatial queries |
| **Windowing & Input** | **SDL3** | `release-3.2.8` | Static link; HiDPI windowing, keyboard/mouse/text/clipboard, gamepads, native dialogs |
| **ECS** | **EnTT** | `v3.14.0` | `entt::registry` owned by `sos::Scene` with lightweight `sos::Entity` handles |
| **Math** | **GLM** | `1.0.1` | `sos::Vec2/Vec3/DVec3/Vec4/Quat/Mat4` aliases |
| **Audio** | **miniaudio** + **stb_vorbis** | `v0.11.21` / `v1.25` | Vendored; WAV, MP3, FLAC, and OGG Vorbis, 3D spatialization, Doppler, 5 mix buses, `ma_lpf_node`, headless `noDevice` mode |
| **3D Navigation** | **Recast & Detour** | `v1.6.0` | True 3D multi-level `dtNavMesh` baking, `.sosnav` binary persistence, and `dtCrowd` steering |
| **Serialization & Logging** | **`nlohmann/json`**, **`spdlog`** | `v3.11.3` / `v1.15.3` | `.sos.json` scenes, `.sosprefab.json`, `.sosmat.json`, `.ui.json`, `game.sos.json` manifests, thread-safe console ring buffer |
| **Profiling & FrameStats** | **Built-in `FrameProfiler`** / **Tracy** (opt-in) | Built-in / `v0.11.1` | Always-on lightweight scope profiler (`SOS_PROFILE_SCOPE_N`) + live `FrameStats` HUD (`F3`), or Tracy via `-DSOS_ENABLE_TRACY=ON` |
| **Typography & Images** | `stb_image`, `stb_truetype`, **Roboto** | `v2.34` / `v1.28` | `assets/fonts/Roboto-Regular.ttf` bundled for crisp TrueType UI |

> **Note:** This engine is developed using generative AI.

---

## Table of Contents

- [Architecture & CMake Targets](#architecture--cmake-targets)
- [Prerequisites & Building the Engine](#prerequisites--building-the-engine)
- [Getting Started: Two Ways to Build a Game](#getting-started-two-ways-to-build-a-game)
  - [Workflow A: Code-First C++20 Project (CMake)](#workflow-a-code-first-c20-project-cmake)
  - [Workflow B: Author in SOS Studio, PIE & Export](#workflow-b-author-in-sos-studio-pie--export)
  - [Vertical-Slice Reference Game (`examples/vertical_slice/`)](#vertical-slice-reference-game-examplesvertical_slice)
- [Developer Guide](#developer-guide)
  - [1. Scenes, Entities (EnTT) & Hierarchies](#1-scenes-entities-entt--hierarchies)
  - [2. Pure C++20 Scripting (`Behavior`, `PropertyBag`, `SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS`)](#2-pure-c20-scripting-behavior-propertybag-sos_register_behavior_with_defaults)
  - [3. Rendering, Materials, glTF 2.0 & Post-Processing](#3-rendering-materials-gltf-20--post-processing)
  - [4. Physics & Character Controller (Jolt)](#4-physics--character-controller-jolt)
  - [5. Heightfield Terrain (1:1 Filament + Jolt)](#5-heightfield-terrain-11-filament--jolt)
  - [6. 3D Spatial Audio (`miniaudio` + `stb_vorbis`)](#6-3d-spatial-audio-miniaudio--stb_vorbis)
  - [7. 3D AI Pathfinding & Crowd Steering (Recast & Detour)](#7-3d-ai-pathfinding--crowd-steering-recast--detour)
  - [8. Hybrid UI v2 (Immediate-Mode + `.ui.json`)](#8-hybrid-ui-v2-immediate-mode--uijson)
  - [9. Input, `GameHost` Controls, Logging, Profiling & `FrameStats`](#9-input-gamehost-controls-logging-profiling--framestats)
  - [10. Serialization, `SosRuntime` & Streamed Procedural Worlds](#10-serialization-sosruntime--streamed-procedural-worlds)
- [Using SOS Studio (`SosEditor`)](#using-sos-studio-soseditor)
- [Technical Guides & Performance Baselines](#technical-guides--performance-baselines)
- [CMake Options, Presets, Tests & CI](#cmake-options-presets-tests--ci)
- [Repository Layout](#repository-layout)
- [License & Third-Party Notices](#license--third-party-notices)

---

## Architecture & CMake Targets

SOS Engine separates headless simulation from GPU/OS integration so game logic, physics, AI, serialization, and editor tools can compile and run in CI without a display or GPU driver:

| Target | Links | What it provides |
| --- | --- | --- |
| **`SosCore`** | `EnTT`, `GLM`, `nlohmann_json`, `spdlog`, `Jolt`, `Recast`/`Detour`/`DetourCrowd`, optional `Tracy` | Headless engine core: `Scene`, `Entity`, `BehaviorRegistry`, `FixedClock`, `FrameProfiler`, `JoltWorld`, `NavMesh`, `TerrainAsset`, `SceneSerializer`, `DataDrivenScene`, `UiContext`/`UiDocument`, `ModelLoader`/`TextureLoader`/`FontLoader`, and `ProceduralWorld`. Zero GPU or window dependency. |
| **`SosEngineLib`** | `SosCore`, `SDL3::SDL3-static`, `Filament::Filament`, `Filament::GltfIO`, `Filament::IblPrefilter`, `miniaudio` + `stb_vorbis` | Full desktop runtime library: `GameHost`, `SdlWindow`, `SdlInput`, `FilamentRenderer`, `FilamentHudRenderer`, `GltfManager`, `IblManager`, `TerrainRenderer`, `DebugRenderer`, and `AudioEngine`. Depends on `SosMaterials`. |
| **`SosMaterials`** | *(build target)* | Compiles all 10 `.mat` shader packages in [`materials/`](materials/) via Filament `matc` into `${CMAKE_BINARY_DIR}/materials/*.filamat`. |
| **`SosEditorLib`** | `SosCore` | Headless Studio IDE library: `EditorState`, `UndoStack`, `EditorCamera`, `ViewportPicker`, `GizmoController`, `PieController`, `ProjectWorkspace`, `AssetDatabase`, `TerrainBrushTool`, `DebugVisualizer`, `ProjectExporter`, and `EditorPanels`. |
| **`SosEditor`** | `SosEditorLib`, `SosEngineLib` | Standalone **SOS Studio v2** desktop IDE (`SOS_BUILD_EDITOR=ON`), or customize with `add_sos_game_editor(...)`. |
| **`SosRuntime`** | `SosEngineLib` | Thin standalone game player (`SOS_BUILD_RUNTIME=ON`) with zero editor code; boots exported `game.sos.json` packages. |

---

## Prerequisites & Building the Engine

### Requirements

- **CMake 3.24+** and **Git**
- A **C++20** compiler:
  - **Windows:** Visual Studio 2022 (or Build Tools) with *Desktop development with C++* and Windows SDK
  - **macOS:** Xcode Command Line Tools (`xcode-select --install`) and `brew install cmake`
  - **Linux (Ubuntu/Debian):** **Clang 15+ with `libc++` (`libc++-dev`, `libc++abi-dev`), `lld`, and `ninja-build`** (Filament's Linux prebuilt SDK is built against `libc++` `std::__1`), plus windowing/graphics/audio headers:
    ```sh
    sudo apt-get update && sudo apt-get install -y \
      clang lld libc++-dev libc++abi-dev ninja-build cmake git \
      libx11-dev libxrandr-dev libxcursor-dev libxi-dev libxext-dev libxfixes-dev \
      libwayland-dev libxkbcommon-dev libgl1-mesa-dev libvulkan-dev libasound2-dev
    ```
- A **Vulkan**, **Metal**, or **OpenGL** capable GPU driver for running windowed apps (`SosCore` headless targets need no GPU; Mesa `llvmpipe` + `xvfb-run` works for Linux headless GPU testing).

### First-Time Configure Note

On first configure, [`cmake/Dependencies.cmake`](cmake/Dependencies.cmake) automatically:
1. Downloads and SHA-256 verifies the prebuilt **Google Filament `v1.81.0`** SDK archive for your OS into `build/_deps/filament` (to reuse a local copy across projects or offline, pass `-DSOS_FILAMENT_DIR=/path/to/filament`).
2. Fetches **SDL3** (`release-3.2.8`), **Jolt Physics** (`v5.2.0`), **EnTT** (`v3.14.0`), **GLM** (`1.0.1`), **`nlohmann/json`** (`v3.11.3`), **`spdlog`** (`v1.15.3`), and **Recast & Detour** (`v1.6.0`) via `FetchContent`.

### Clone, Build & Verify

**Windows (PowerShell, Visual Studio 2022):**
```powershell
git clone -b v2-filament https://github.com/JSRGolu/SOS-Engine.git
cd SOS-Engine
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --parallel
ctest --preset windows-msvc-release

# Launch SOS Studio (Vulkan default; pass --gl to force OpenGL)
.\build-windows-release\Release\SosEditor.exe
```

**Linux (Clang + `libc++` + Ninja):**
```sh
git clone -b v2-filament https://github.com/JSRGolu/SOS-Engine.git
cd SOS-Engine
cmake --preset linux-clang-release
cmake --build --preset linux-clang-release --parallel
ctest --preset linux-clang-release

# Launch SOS Studio
./build-linux-release/SosEditor
```

**macOS (Apple Silicon / Universal):**
```sh
git clone -b v2-filament https://github.com/JSRGolu/SOS-Engine.git
cd SOS-Engine
cmake --preset macos-release
cmake --build --preset macos-release --parallel
ctest --preset macos-release

# Launch SOS Studio
./build-macos-release/SosEditor
```

---

## Getting Started: Two Ways to Build a Game

### Workflow A: Code-First C++20 Project (CMake)

Keep your game in its own repository or folder outside `SOS-Engine` so engine updates stay clean:

```text
MyGame/
├── CMakeLists.txt
├── src/
│   └── main.cpp
├── Assets/              # .glb/.gltf, .obj/.mtl, .png, .wav/.ogg/.mp3/.flac, .hdr, .ui.json
└── SOS-Engine/          # Cloned or git-submoduled (v2-filament branch)
```

#### 1. `CMakeLists.txt`

Link `SosEngineLib` and call `sos_deploy_runtime_assets` (defined in [`cmake/FilamentMaterials.cmake`](cmake/FilamentMaterials.cmake)) to deploy compiled `.filamat` shaders and bundled fonts beside your executable:

```cmake
cmake_minimum_required(VERSION 3.24)
project(MyGame VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Point to your clone/submodule of SOS-Engine (v2-filament)
set(SOS_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/SOS-Engine" CACHE PATH "Path to SOS-Engine")
add_subdirectory("${SOS_ENGINE_DIR}" sos_engine_build)

add_executable(MyGame src/main.cpp)
target_link_libraries(MyGame PRIVATE SosEngineLib)
sos_deploy_runtime_assets(MyGame "${SOS_ALL_FILAMAT}")
```

> **Why `sos_deploy_runtime_assets` matters:** `GameHost` loads compiled Filament materials from `<exe_dir>/materials/` and TrueType UI fonts from `<exe_dir>/assets/fonts/`. When included via `add_subdirectory`, `SOS_BUILD_TESTS`, `SOS_BUILD_EDITOR`, `SOS_BUILD_RUNTIME`, and `SOS_ENABLE_WARNINGS` default to `OFF` automatically.

#### 2. Minimal Playable Game (`src/main.cpp`)

```cpp
#include "game/GameHost.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/SceneManager.hpp"
#include <string_view>

class SpinBehavior final : public sos::Behavior {
    float speed_ = 1.5f;

  public:
    SpinBehavior() = default;
    explicit SpinBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
        sos::PropertyBag bag{&props};
        speed_ = bag.getFloat("speed", 1.5f);
    }

    void onUpdate(double dt) override {
        auto &tr = entity().transform();
        tr.rotation.y += speed_ * float(dt);
        tr.orientation.reset();
    }
};
SOS_REGISTER_BEHAVIOR("Spin", SpinBehavior);

class SandboxScene final : public sos::Scene {
    void build() override {
        using namespace sos;

        // Static stone floor backed by a Jolt box collider
        auto floor = spawn("Floor", {0.f, -0.5f, 0.f});
        floor.transform().scale = {16.f, 1.f, 16.f};
        MeshComponent fm;
        fm.asset = PrimitiveFactory::createCube();
        auto floorMat = MaterialAsset::stone({0.42f, 0.45f, 0.49f});
        floorMat->uvScale = 8.f;
        fm.material = std::move(floorMat);
        floor.emplace<MeshComponent>(std::move(fm));
        floor.emplace<ColliderComponent>(ColliderComponent{
            Shape::Box, {8.f, 0.5f, 8.f}, 0.5, 0.0, false, PhysicsLayer::World, PhysicsLayer::All});

        // Dynamic copper cube with Jolt RigidBody + custom Behavior
        auto cube = spawn("HeroCube", {0.f, 3.0f, 0.f});
        MeshComponent cm;
        cm.asset = PrimitiveFactory::createCube();
        cm.material = MaterialAsset::metal({0.92f, 0.56f, 0.28f}, 0.22f);
        cube.emplace<MeshComponent>(std::move(cm));
        cube.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {0.5f, 0.5f, 0.5f}});
        cube.emplace<RigidBodyComponent>();
        cube.attach<SpinBehavior>();

        // Sun lighting, AgX post-processing & third-person camera
        lighting.sunDirection = unit({-0.55f, 0.82f, 0.38f});
        lighting.sunIntensity = 1.05f;
        lighting.post = PostSettings::stylizedArcade();

        cameraTarget = cube.id();
        rig.mode = CameraMode::ThirdPerson;
        rig.follow(cube.transform().position, 0.0);
    }

    void drawHud(sos::HudCanvas &hud) const override {
        hud.text(20.f, 20.f, "MY SOS GAME", 1.5f, {0.95f, 0.96f, 0.98f});
    }
};

int main(int argc, char **argv) {
    sos::SceneManager scenes;
    scenes.add("Sandbox", [] { return std::make_unique<SandboxScene>(); });

    sos::GraphicsSettings gfx;
    gfx.windowTitle = "My SOS Game";
    gfx.width = 1280;
    gfx.height = 720;
    gfx.highDpi = true;
    gfx.antialiasing = sos::Antialiasing::Msaa4;
    gfx.debugOverlay = true;

    bool smoke = argc == 2 && std::string_view(argv[1]) == "--smoke-test";
    return sos::GameHost{gfx, argc > 0 && argv ? argv[0] : ""}.run(scenes, smoke);
}
```

#### 3. Build & Run

```sh
# Linux (Clang + libc++ + Ninja)
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build --target MyGame --parallel
./build/MyGame
```

Pass `--smoke-test` to run an automated 90-frame GPU verification pass (cycling render scales and scene reloads) and exit `0`.

---

### Workflow B: Author in SOS Studio, PIE & Export

1. Launch `SosEditor` (or a game-linked editor built with `add_sos_game_editor`) and create or open a `.sosproj` workspace (`Assets/`, `Scenes/`, `Prefabs/`, `UI/`, `Scripts/`).
2. Assemble scenes visually: spawn primitives or drag `.glb`/`.gltf`/`.obj` models, sculpt heightfield terrain, tune lighting/IBL/Look Presets, build `.ui.json` HUDs, and attach built-in behaviors (`Spinner`, `Floater`, `ThirdPersonMover`, `CharacterMover`, `PatrolAgent`, `ScriptRules`) or custom C++20 behaviors in `Scripts/`.
3. **Custom C++20 PIE (`add_sos_game_editor`):** In your project's `CMakeLists.txt` (with `SOS_BUILD_EDITOR=ON`), call:
   ```cmake
   add_sos_game_editor(MyGameEditor SOURCES Scripts/MyBehaviors.cpp)
   ```
   This builds a full SOS Studio binary containing your `SOS_REGISTER_BEHAVIOR*` classes so they appear in the Inspector dropdown and run natively when you press **`F5`** (Play-in-Editor).
4. Choose **File → Export Game...** to export either:
   - **Standalone App:** Ready-to-run folder containing `<GameName>` (`.exe` on Windows, copied from `SosRuntime`), `game.sos.json`, `materials/`, `assets/fonts/`, `THIRD_PARTY_NOTICES.md`, and your project folders.
   - **C++20 CMake Project:** Generates a clean `<GameName>_Cpp/` project with `CMakeLists.txt`, `src/CustomBehaviors.hpp` (auto-including `Scripts/*.hpp`), and `src/main.cpp` booting your exported `game.sos.json` via `sos::DataDrivenScene`.

---

### Vertical-Slice Reference Game (`examples/vertical_slice/`)

`examples/vertical_slice/` (*Outpost Dawn*) demonstrates a complete end-to-end SOS Engine v2 game combining sculpted terrain (`outpost.sosterrain`), GPU-instanced foliage (`InstancedMeshComponent`), static `.glb` props + rigged 2-clip `.glb` player character (`hero_rigged.glb` with `"Idle"`/`"Run"` crossfade and `"Hand_R"` socket), Jolt `CharacterControllerComponent` + triggers (`JumpPad`), Recast/Detour `PatrolAgent` & `SentinelAiBehavior` (`outpost.sosnav`), raycast beacon interaction, spatial `.ogg` audio, `.ui.json` HUD bindings, `.sos.json` serialization, Studio PIE (`VerticalSliceEditor` via `add_sos_game_editor`), and standalone C++20 CMake export.

```sh
./build/examples/vertical_slice/VerticalSliceGame --smoke-test
./build/examples/vertical_slice/VerticalSliceEditor --project examples/vertical_slice/assets/game.sosproj.json --open examples/vertical_slice/assets/Scenes/Main.sos.json
```

---

## Developer Guide

### 1. Scenes, Entities (EnTT) & Hierarchies

Headers: [`Scene.hpp`](include/scene/Scene.hpp) · [`Entity.hpp`](include/scene/Entity.hpp) · [`Components.hpp`](include/scene/Components.hpp) · [`TransformComponent.hpp`](include/scene/TransformComponent.hpp) · [`SceneManager.hpp`](include/scene/SceneManager.hpp)

- `Scene` owns an `entt::registry` (`scene.registry()`), a fixed **60 Hz** `FixedClock` with transform interpolation (`interpolateTransforms = true`), a `JoltWorld` (`scene.physics`), `SceneAudio` (`scene.audio`), `SceneLighting` (`scene.lighting`), `CameraRig` (`scene.rig`), and optional `NavMesh` (`scene.navMesh`).
- `Entity` is a lightweight non-owning handle (`{entt::entity, Scene*}`) returned **by value** from `spawn()`, `find()`, and `findByName()`.
  - **Lifetime rule:** Persist `std::uint64_t` UUIDs (`e.id()`) across frames and resolve them in O(1) via `scene.find(id)`. Check `if (e)` before use; never store raw pointers to components across ticks.
- Use `e.emplace<T>(...)`, `e.get<T>()`, `e.tryGet<T>()`, `e.has<T>()`, `e.remove<T>()`, or query directly with EnTT views (`registry().view<TransformComponent, MeshComponent>()`).
- Build parent-child hierarchies with `child.setParent(parent.id())` (cycle-checked, cached dirty world transforms via `scene.worldTransform(e)`). Calling `parent.destroy()` marks the entire subtree for end-of-tick cleanup.
- Switch scenes or exit from gameplay code via `scene().requestScene("Level2")` and `scene().requestQuit()`.

```cpp
auto turret = spawn("Turret", {0.f, 1.f, 0.f});
auto barrel = spawn("Barrel", {0.f, 0.4f, -1.2f});
barrel.setParent(turret.id()); // Local offset relative to Turret
```

---

### 2. Pure C++20 Scripting (`Behavior`, `PropertyBag`, `SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS`)

Headers: [`Behavior.hpp`](include/scene/Behavior.hpp) · [`BehaviorRegistry.hpp`](include/scene/BehaviorRegistry.hpp) · [`ScriptBehavior.hpp`](include/scene/ScriptBehavior.hpp)

SOS Engine uses **pure C++20** for all gameplay scripting (no embedded scripting VM). Subclass `sos::Behavior` and override any lifecycle callbacks you need:

- `onStart()` / `onDestroy()` — once before first update and on entity destruction/scene clear
- `onEnable()` / `onDisable()` — when `TagComponent::active` changes
- `onUpdate(double dt)` / `onLateUpdate(double dt)` — variable render-rate pre-step and post-physics pass
- `onFixedUpdate(double fixedDt)` — deterministic 60 Hz physics/gameplay step
- `onCollisionEnter/Stay/Exit(Entity *other, ...)` — Jolt solid contact events (`ContactInfo{point, normal, impulse}`)
- `onTriggerEnter/Stay/Exit(Entity *other)` — Jolt trigger overlap events (`other` may be `nullptr` on exit if the other entity was destroyed)

Attach directly in C++ (`entity.attach<MyBehavior>(args...)`) or self-register with `SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS` so scenes loaded by `SceneSerializer` / `DataDrivenScene` / SOS Studio expose default properties in the Inspector and pass overrides through `PropertyBag` (this exact class is compile-and-run verified in [`tests/DeterminismTests.cpp`](tests/DeterminismTests.cpp)):

```cpp
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Entity.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include <string>

class JumpPad final : public sos::Behavior {
    float launchSpeed_ = 12.f;
    std::string sfxPath_ = "assets/audio/jump.ogg";

  public:
    JumpPad() = default;
    explicit JumpPad(const sos::BehaviorRegistry::PropertyMap &props) {
        sos::PropertyBag bag{&props};
        launchSpeed_ = bag.getFloat("launchSpeed", 12.f);
        sfxPath_ = bag.getString("sfxPath", "assets/audio/jump.ogg");
    }

    void onTriggerEnter(sos::Entity *other) override {
        if (!other || !other->valid())
            return;
        if (auto *cc = other->tryGet<sos::CharacterControllerComponent>()) {
            cc->velocity.y = launchSpeed_;
        } else if (auto *rb = other->tryGet<sos::RigidBodyComponent>()) {
            rb->velocity.y = launchSpeed_;
        }
        if (!sfxPath_.empty()) {
            scene().audio.playAt(sfxPath_, entity().transform().position, 0.85f);
        }
    }
};
SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "JumpPad", JumpPad, {{"launchSpeed", "12.0"}, {"sfxPath", "assets/audio/jump.ogg"}});
```

**Built-in registered behaviors:** `ScriptRules` (data-driven trigger/action rules), `Spinner`, `Floater`, `ThirdPersonMover`, `CharacterMover` (drives `CharacterControllerComponent`), and `PatrolAgent` (drives `NavAgentComponent`).

---

### 3. Rendering, Materials, glTF 2.0 & Post-Processing

Headers: [`FilamentRenderer.hpp`](include/render/FilamentRenderer.hpp) · [`GltfManager.hpp`](include/render/GltfManager.hpp) · [`MaterialAsset.hpp`](include/render/MaterialAsset.hpp) · [`SceneLighting.hpp`](include/scene/SceneLighting.hpp) · [`PostSettings.hpp`](include/render/PostSettings.hpp) · [`PointLightComponent.hpp`](include/scene/PointLightComponent.hpp) · [`AssetCache.hpp`](include/assets/AssetCache.hpp) · [`AssetPaths.hpp`](include/assets/AssetPaths.hpp)

`FilamentRenderer` selects **Vulkan** on Windows/Linux and **Metal** on macOS by default, with **OpenGL** available via `FilamentRendererConfig::preferOpenGl = true` (or `--gl` in `SosEditor`).

#### Materials & Dual-Range Shading (`MaterialAsset`)

Every `MeshComponent` accepts a `MaterialPtr` (`std::shared_ptr<const MaterialAsset>`) supporting 6 texture slots (`customAlbedo` sRGB, `customNormal` linear, `customHeight`, `customRoughness` with `metallicRoughnessPacked`, `customAo`, `customEmissive` sRGB), procedural textures, `ClearCoat`, `AlphaMode::Opaque / Mask / Blend`, and both `ShadingModel::StandardPbr` and `ShadingModel::StylizedToon`:

```cpp
auto stone   = MaterialAsset::stone({0.42f, 0.45f, 0.49f});
auto metal   = MaterialAsset::metal({0.88f, 0.84f, 0.76f}, /*roughness=*/0.18f);
auto paint   = MaterialAsset::carPaint({0.88f, 0.12f, 0.14f}, /*roughness=*/0.22f);
auto plastic = MaterialAsset::stylizedPlastic({0.96f, 0.32f, 0.44f}, 0.32f, 0.45f);
auto cel     = MaterialAsset::toon({0.28f, 0.76f, 0.96f}, {0.22f, 0.24f, 0.46f}, /*steps=*/3);
auto glass   = MaterialAsset::glass({0.58f, 0.86f, 0.98f}, /*opacity=*/0.34f, /*roughness=*/0.06f);
auto holo    = MaterialAsset::hologram({0.22f, 0.85f, 1.0f}, /*emission=*/3.2f, /*opacity=*/0.55f);

// Alpha-cutout foliage (casts perforated shadows)
auto leaf = std::make_shared<MaterialAsset>();
leaf->customAlbedo = cache.texture(root / "Assets/leaf.png", /*srgb=*/true).value;
leaf->alphaMode = AlphaMode::Mask;
leaf->doubleSided = true;
```

> **Note on `MaterialPtr`:** `MeshComponent::material` is `std::shared_ptr<const MaterialAsset>`. Configure fields (`uvScale`, `roughness`, etc.) on the mutable `std::shared_ptr<MaterialAsset>` returned by the factory before assigning it to `mc.material`.

#### Loading 3D Models (glTF 2.0 via `GltfManager` & Wavefront OBJ)

- **glTF 2.0 (`.glb` / `.gltf`) — Recommended:** Attach `GltfModelComponent` to render and animate directly through `GltfManager` (Filament's native `gltfio` pipeline with template instancing, Draco/KTX2/Basis support, skeletal skinning, clip crossfading via `blendToClip()`, and bone socket queries via `FilamentRenderer::gltfBoneWorldTransform`):
  ```cpp
  auto hero = spawn("Hero", {0.f, 0.f, -4.f});
  hero.emplace<GltfModelComponent>(GltfModelComponent{
      .path = AssetPaths::pathToUtf8(root / "Assets/hero.glb"),
      .activeClip = 0,
      .playing = true,
      .loop = true,
      .speed = 1.0f
  });
  ```
- **Wavefront `.obj` + `.mtl` (and entity-tree inspection):** Load through `AssetCache` (thread-safe `weak_ptr` deduplicated + bounded soft-retention LRU) and spawn into the scene:
  ```cpp
  AssetCache cache;
  auto root = AssetPaths::resourceRoot(argv[0]);
  if (auto res = cache.model(AssetPaths::resolve(root, "Assets/prop.obj"))) {
      Entity prop = res.value->spawnInto(*this, "Prop", {2.f, 0.f, 0.f});
  }
  ```
- **GPU Instancing & VFX:** Attach `InstancedMeshComponent` for hardware-instanced meshes (automatically batched up to `Engine::getMaxAutomaticInstances()`), `ParticleEmitterComponent` for billboard/stretched particles, and `TrailComponent` for 3D ribbon trails.
- Use `AssetPaths::resolveWithin(baseDir, relPath)` whenever loading untrusted/external relative asset paths to block path-traversal (`..`) and symlink escapes.

#### Lighting, IBL, Shadows & Post-Processing

```cpp
// Directional sun + cascaded shadow maps (1..4 cascades)
lighting.sunDirection = unit({-0.55f, 0.82f, 0.38f});
lighting.sunIntensity = 1.05f;
lighting.shadowCascades = 4;
lighting.shadowResolution = 2048;

// Equirectangular HDRI skybox & IBL prefiltering (.hdr), or procedural sky fallback
lighting.hdriPath = AssetPaths::pathToUtf8(root / "Assets/studio.hdr");
lighting.iblIntensity = 1.0f;

// 24-hour procedural sky & sun helper
TimeOfDay::apply(lighting, /*hourOfDay=*/18.2);
// Or animate continuously:
spawn("Clock").attach<TimeOfDayController>(/*startHour=*/17.5, /*hoursPerMin=*/1.5);

// Local point light or spotlight
auto lamp = spawn("Lamp", {-2.4f, 2.5f, 1.8f});
lamp.emplace<PointLightComponent>(PointLightComponent{{1.f, 0.78f, 0.45f}, 3.6f, 12.f});
auto spot = spawn("Spot", {0.f, 5.f, 0.f});
spot.emplace<PointLightComponent>(
    PointLightComponent::spot({1.f, 0.95f, 0.85f}, 6.f, 18.f, {0.f, -1.f, 0.f}, 20.0, 35.0));

// Built-in AgX post-processing presets (or configure fields individually)
lighting.post = PostSettings::realisticCinema(); // or neutral() / stylizedArcade()
```

---

### 4. Physics & Character Controller (Jolt)

Headers: [`JoltWorld.hpp`](include/physics/JoltWorld.hpp) · [`ColliderComponent.hpp`](include/scene/ColliderComponent.hpp) · [`RigidBodyComponent.hpp`](include/scene/RigidBodyComponent.hpp) · [`CharacterControllerComponent.hpp`](include/scene/CharacterControllerComponent.hpp) · [`Ray.hpp`](include/physics/Ray.hpp) · [`CameraRig.hpp`](include/render/CameraRig.hpp)

- **Static geometry:** Attach `ColliderComponent` (`Shape::Box`, `Sphere`, `Capsule`, `ConvexHull`, `Mesh`—including automatic geometry extraction from `GltfModelComponent` via `ModelLoader::extractGltfGeometry`) with 32-bit `PhysicsLayer` filtering (`layer` / `mask`). Set `isTrigger = true` for overlap volumes.
- **Dynamic / Kinematic bodies:** Add `RigidBodyComponent` (`MotionType::Dynamic`, `Kinematic`, or `Static`, mass, friction, restitution, damping, per-axis rotation locks) or drive bodies via `physics->addForce(...)`, `addImpulse(...)`, `setLinearVelocity(...)`, and `moveKinematic(...)`.
- **Character Controller (`JPH::CharacterVirtual`):** Add `CharacterControllerComponent` for slope-aware, step-up character movement (compatible with the built-in `CharacterMover` behavior):
  ```cpp
  auto player = spawn("Player", {0.f, 1.2f, 0.f});
  CharacterControllerComponent cc;
  cc.radius = 0.4f;
  cc.height = 1.8f;
  cc.walkSpeed = 6.5f;
  cc.jumpSpeed = 7.5f;
  player.emplace<CharacterControllerComponent>(cc);
  ```
- **Spatial Queries & Screen Picking:**
  ```cpp
  Ray ray = rig.screenToWorldRay(input.mouseX, input.mouseY, input.width, input.height);
  if (auto hit = physics->raycast(*this, ray, 100.0, PhysicsLayer::All)) {
      Entity target = find(hit->entity); // hit->entity == 0 when hitting streamed terrain
      // hit->point, hit->normal, hit->distance
  }

  // Also available: physics->sphereCast(...), capsuleCast(...), overlapSphere(...), overlapBox(...)
  // Enable third-person camera wall avoidance:
  rig.avoidCollisions = true;
  ```

---

### 5. Heightfield Terrain (1:1 Filament + Jolt)

Headers: [`TerrainAsset.hpp`](include/scene/TerrainAsset.hpp) · [`TerrainRenderer.hpp`](include/render/TerrainRenderer.hpp)

`TerrainAsset` uses row-major `float` grids (`64`, `128`, `256`, or `512`) and per-cell hole masks mapped 1:1 to Jolt's `HeightFieldShape` (`cNoCollisionValue`) without resampling, while `TerrainRenderer` streams 32×32 GPU patches with 4-layer triplanar PBR splatmaps (`sos_terrain_4layer.mat`):

```cpp
auto terrainEnt = spawn("Terrain", {0.f, 0.f, 0.f});
auto asset = TerrainAsset::createFlat(/*gridSize=*/128, /*cellSize=*/1.0f);
asset->setHeightAt(64, 64, 4.5f);
asset->markDirtyRect(63, 63, 65, 65);
// Save/load compact binary ".sosterrain" files:
// asset->saveBinary("Assets/level1.sosterrain");
terrainEnt.emplace<TerrainComponent>(TerrainComponent{asset});
```

---

### 6. 3D Spatial Audio (`miniaudio` + `stb_vorbis`)

Headers: [`SceneAudio.hpp`](include/scene/SceneAudio.hpp) · [`AudioSourceComponent.hpp`](include/scene/AudioSourceComponent.hpp) · [`AudioEngine.hpp`](include/audio/AudioEngine.hpp) · [`AudioTypes.hpp`](include/audio/AudioTypes.hpp)

`Scene::audio` automatically tracks `Scene::rig.camera` as the 3D listener and synchronizes all `AudioSourceComponent` entities (including clamped Doppler velocity and per-entity `ma_lpf_node` low-pass occlusion). Commands called during `Scene::build()` are buffered until `GameHost` / `EditorApp` attaches the `AudioEngine` backend.

Supported formats: **WAV, MP3, FLAC, OGG** (via vendored `stb_vorbis.c`). Mix buses: `Master`, `Sfx`, `Music`, `Ambience`, `Ui`. Real-time PCM peak metering (`AudioTelemetry::peakDb`) feeds the `F3` stats overlay and Studio Audio Deck.

```cpp
// Background music with cross-fade
audio.playMusic("Assets/audio/theme.ogg", /*volume=*/0.5f, /*fadeSeconds=*/1.0f);

// Fire-and-forget 2D UI or 3D positional one-shots
audio.playOneShot("Assets/audio/click.wav", 0.8f, 1.0f, AudioBus::Ui);
audio.playAt("Assets/audio/explosion.wav", {4.f, 1.f, -2.f}, 0.9f);

// Looping 3D entity emitter with Doppler and low-pass occlusion
auto drone = spawn("Drone", {0.f, 3.f, -8.f});
AudioSourceComponent src;
src.clipPath = "Assets/audio/hum.wav";
src.loop = true;
src.playOnStart = true;
src.dopplerFactor = 1.0f;
src.lowPassCutoff = 1200.f;
drone.emplace<AudioSourceComponent>(std::move(src));
```

---

### 7. 3D AI Pathfinding & Crowd Steering (Recast & Detour)

Headers: [`NavMesh.hpp`](include/ai/NavMesh.hpp) · [`NavAgentComponent.hpp`](include/ai/NavAgentComponent.hpp) · [`GameplayAi.hpp`](include/ai/GameplayAi.hpp)

Bake a multi-level 3D NavMesh directly from scene meshes, `GltfModelComponent`s, `InstancedMeshComponent`s, non-trigger colliders, and terrains (`NavMesh::bakeFromScene`, or load pre-baked `.sosnav` files with `NavMesh::loadBinary`), query paths manually, or let `dtCrowd` steer `NavAgentComponent` entities inside `Scene::fixed()`:

```cpp
// Bake from current scene geometry (call after spawning level geometry in build())
NavMeshSettings navCfg;
navCfg.agentRadius = 0.5f;
navCfg.agentHeight = 2.0f;
navMesh = NavMesh::bakeFromScene(*this, navCfg);

// Direct path query
if (navMesh && navMesh->valid()) {
    std::vector<Vec3> waypoints = navMesh->findPath({0.f, 0.f, 0.f}, {12.f, 0.f, -8.f});
}

// Autonomous crowd-steered agent (updated automatically every fixed step)
auto guard = spawn("Guard", {0.f, 0.f, 0.f});
NavAgentComponent agent;
agent.maxSpeed = 4.0f;
agent.setDestination({12.f, 0.f, -8.f});
guard.emplace<NavAgentComponent>(agent);
```

---

### 8. Hybrid UI v2 (Immediate-Mode + `.ui.json`)

Headers: [`UiContext.hpp`](include/game/UiContext.hpp) · [`UiDocument.hpp`](include/game/UiDocument.hpp) · [`HudCanvas.hpp`](include/game/HudCanvas.hpp) · [`FontAsset.hpp`](include/assets/FontAsset.hpp)

All UI renders through Filament's single-pass SDF UI shader (`sos_ui_sdf.mat`) with TrueType `.ttf`/`.otf` atlases, rounded/bordered panels, soft drop shadows, gradients, radial arcs, images/9-slice, Z-ordered layers, and HiDPI scissor clipping.

#### Immediate-Mode (`Scene::drawUi(UiContext &)`)

```cpp
void drawUi(sos::UiContext &ui) override {
    if (ui.beginAnchoredPanel("Hud", sos::UiAnchor::TopLeft, 280.f, 130.f, 16.f, 16.f,
                              "PLAYER", sos::UiPanelMode::Passive)) {
        ui.progressBar("HP", hp / maxHp, {0.90f, 0.26f, 0.24f}, "85 / 100");
        if (ui.beginHStack("Bar", 30.f)) {
            if (ui.button("INVENTORY", 0.f, true)) showBag = !showBag;
            ui.badge("LVL 7", {0.96f, 0.68f, 0.30f});
            ui.endHStack();
        }
        ui.endPanel();
    }

    // Escape hatch for custom widgets with built-in hit-testing, drag & tooltips:
    auto rect = ui.allocateRect(120.f, 40.f);
    if (auto st = ui.interact("SkillSlot", rect); st.clicked) castSkill();
    ui.tooltip("Click to cast");
}
```

#### Declarative JSON UI (`UiDocument` + `UiBindings`)

Author `.ui.json` screens visually in SOS Studio's UI Designer (or by hand), bind live C++ state/callbacks, and optionally hot-reload on disk edits:

```cpp
auto loaded = sos::UiDocument::loadFile("Assets/ui/hud.ui.json", &cache);
sos::UiBindings bindings;
bindings.bindFloat("hp_bar", &hpFraction);
bindings.onClick("play_btn", [&] { startMatch(); });
bindings.bindCustom("minimap_slot", [&](sos::UiContext &ui, sos::UiRect r) {
    drawMinimap(ui.canvas(), r);
});

// Inside Scene::drawUi(sos::UiContext &ui):
loaded.document->reloadIfModified(&cache);
loaded.document->draw(ui, bindings);
```

Set `gfx.showHostBar = false` and `gfx.enableHostHotkeys = false` on `GraphicsSettings` when shipping a game with its own menus and HUD.

---

### 9. Input, `GameHost` Controls, Logging, Profiling & `FrameStats`

Headers: [`GameHost.hpp`](include/game/GameHost.hpp) · [`GraphicsSettings.hpp`](include/render/GraphicsSettings.hpp) · [`GameInput.hpp`](include/game/GameInput.hpp) · [`InputMap.hpp`](include/input/InputMap.hpp) · [`Log.hpp`](include/core/Log.hpp) · [`Profile.hpp`](include/core/Profile.hpp) · [`FrameStats.hpp`](include/render/FrameStats.hpp)

- **Input:** Read `scene().input` for movement axes (`movement.forward/right/sprint`), mouse position/deltas (`mouseX/Y`, `lookX/Y`, `scrollX/Y`, `mouseLeft/Right/Middle`), gamepad axes/triggers (`gamepadMoveX/Y`, `gamepadLookX/Y`), key states (`keyPressed(KeyCode::E)`), and named actions configured on `host.inputMap()` (`input.actionPressed("Dash")`).
- **Built-in `GameHost` controls:**

| Input | Action |
| --- | --- |
| **W A S D / Arrows / Shift / Space** | `input.movement`, `input.jump` |
| **Mouse + LMB** | Captured look in `CameraMode::FirstPerson`, or `input.fire` in Third-Person / Top-Down |
| **F1 / Esc** | Release mouse & toggle built-in 4-tab Settings Menu (Graphics, Post, Audio, Controls; persists to `GraphicsSettings::settingsPath`) |
| **1 – 9 / R** | Switch scenes in `SceneManager` / reload current scene *(when `enableHostHotkeys = true`)* |
| **F3 / Shift+F3 / F4** | Toggle live `FrameStats` overlay / cycle render scale (`100 → 85 → 75 → 50%`) / cycle AA *(when `debugOverlay = true`)* |

- **Logging (`spdlog`):** Call `SOS_LOG_INFO("...")`, `SOS_LOG_WARN("...")`, `SOS_LOG_ERROR("...")`, `SOS_LOG_DEBUG("...")` (thread-safe and captured in SOS Studio's Console ring buffer).
- **Built-in Profiler & `FrameStats`:** Annotate frames with `SOS_PROFILE_FRAME()` and scopes with `SOS_PROFILE_SCOPE()` / `SOS_PROFILE_SCOPE_N("PassName")`.
  - When `TRACY_ENABLE` is off (default), `sos::FrameProfiler` records thread-safe per-frame scope timings with zero steady-state heap allocations and feeds `FrameStatsTracker` / `GameHost`'s `F3` overlay (live FPS, 60-frame avg ms, CPU Sim/Phys/Nav/Render/UI ms, GPU draws/triangles/entities/rebuilds/instances/VFX, and audio voices/peak dB).
  - Configure with `-DSOS_ENABLE_TRACY=ON` to stream scopes directly to **Tracy Profiler `v0.11.1`**.

---

### 10. Serialization, `SosRuntime` & Streamed Procedural Worlds

Headers: [`SceneSerializer.hpp`](include/scene/SceneSerializer.hpp) · [`DataDrivenScene.hpp`](include/game/DataDrivenScene.hpp) · [`ProceduralWorld.hpp`](include/scene/ProceduralWorld.hpp)

- **JSON Scene Save/Load:** `SceneSerializer::saveFile("Scenes/Main.sos.json", scene, assetRoot)` and `SceneSerializer::loadFile(...)` round-trip lighting, post settings, camera rig, hierarchies, transforms, meshes/materials, glTF models, terrains, colliders, rigid bodies, character controllers, lights, reflection probes, audio sources, NavAgents, particles, trails, and `ScriptComponent`s.
- **Standalone Data-Driven Player (`SosRuntime`):**
  ```sh
  ./build-linux-release/SosRuntime --manifest path/to/game.sos.json
  ./build-linux-release/SosRuntime --manifest path/to/game.sos.json --smoke-test
  ```
- **Procedural Worlds (Headless PCG):** Call `enableWorld(seeds, radiusChunks, budgetPerTick)` inside `Scene::build()` to stream deterministic multi-biome Marching Cubes chunk data in `SosCore` around the camera (`procedural->nextEpoch()` advances temporal epochs; attach chunk meshes to `MeshComponent` entities to render).

---

## Using SOS Studio (`SosEditor`)

### CLI Options

```sh
./build-linux-release/SosEditor                                 # Default Vulkan (Metal on macOS)
./build-linux-release/SosEditor --gl                            # Force OpenGL backend
./build-linux-release/SosEditor --project path/to/My.sosproj    # Open project workspace
./build-linux-release/SosEditor --open path/to/Main.sos.json    # Open scene on startup
./build-linux-release/SosEditor --smoke-test                    # 60-frame GPU smoke test
./build-linux-release/SosEditor --smoke-test --dump-frame f.ppm # Capture rendered frame to PPM
```

### Core Workspace & Shortcuts

SOS Studio provides a docked native UI (`Roboto` typography) with Hierarchy, Filament 3D Viewport (`Wire | Solid | LookDev | Render` + rolling `FrameStats` FPS/ms/draw/triangle telemetry + X-ray gizmos), Inspector (all v2 components + dynamic `BehaviorRegistry` dropdown), Assets Window (drag-and-drop), Effects & 1-Click Look Presets (`Neutral Studio`, `Stylized`, `Realistic Cinema`), Terrain Sculpt/Paint Editor, Visual `.ui.json` Designer, Jolt/NavMesh Debug Overlays, Console, and **File → Export Game...**.

| Shortcut | Action |
| --- | --- |
| **RMB + WASD / Q E** | Fly viewport camera (Alt+LMB Orbit, MMB Pan, Scroll Zoom) |
| **Q / W / E / R** | Select / Move / Rotate / Scale gizmo |
| **X / G / F / Z** | Toggle World/Local space / Snap / Focus selected / Cycle viewport shading |
| **F5 / F6** | Start or Stop Play-in-Editor (PIE) / Pause PIE |
| **Ctrl+N / O / S / Shift+S** | New / Open / Save / Save As scene |
| **Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z)** | Undo / Redo |
| **Ctrl+D / Delete** | Duplicate / Delete selected entity |

---

## Technical Guides & Performance Baselines

- **Technical Guides:**
  - [`docs/guides/blender_to_sos_gltf.md`](docs/guides/blender_to_sos_gltf.md) — Blender 4.x `.glb` export, NLA clips, bone sockets & collision extraction
  - [`docs/guides/materials_and_shaders.md`](docs/guides/materials_and_shaders.md) — `MaterialAsset`, `matc` `.filamat` pipeline, custom shaders, 4-layer terrain & SDF UI
  - [`docs/guides/game_project_workflow.md`](docs/guides/game_project_workflow.md) — `.sosproj` structure, C++20 `Behavior`s, `add_sos_game_editor` PIE & `ProjectExporter`
  - [`docs/guides/architecture_and_threading.md`](docs/guides/architecture_and_threading.md) — 4-layer architecture, 60 Hz fixed-step determinism, coordinates & thread safety
- **Measured Performance:**
  - [`docs/perf/baseline-v2.md`](docs/perf/baseline-v2.md) — Current v2.0 measured CTest, GPU, Editor, and headless simulation benchmarks (legacy v1 OpenGL baselines are archived in `docs/perf/baseline-A.md`, `baseline-BE.md`, `baseline-v0.3-M1.md`).

---

## CMake Options, Presets, Tests & CI

### CMake Options & Presets

Preset configurations in [`CMakePresets.json`](CMakePresets.json): `linux-clang-release`, `linux-clang-asan`, `macos-release`, `windows-msvc-release`.

| Option | Default | Purpose |
| --- | --- | --- |
| `SOS_BUILD_TESTS` | `ON` (top-level) | Build the 8 headless CTest suites and `SosGpuTests` target |
| `SOS_BUILD_EDITOR` | `ON` (top-level) | Build `SosEditorLib` and `SosEditor` (SOS Studio) |
| `SOS_BUILD_RUNTIME` | `ON` (top-level) | Build standalone `SosRuntime` player |
| `SOS_BUILD_EXAMPLES` | `ON` (top-level) | Build `examples/vertical_slice/` (`VerticalSliceGame`, `VerticalSliceEditor`, `VerticalSliceTests`) |
| `SOS_ENABLE_WARNINGS` | `ON` (top-level) | `/W4 /permissive- /Zc:__cplusplus /utf-8` (MSVC) or `-Wall -Wextra` (Clang/GCC) |
| `SOS_ENABLE_IPO` | `OFF` | Enable LTO/IPO on `Release` / `RelWithDebInfo` |
| `SOS_ENABLE_TRACY` | `OFF` | Fetch and link Tracy Profiler `v0.11.1` |
| `SOS_ENABLE_ASAN` / `UBSAN` / `TSAN` | `OFF` | Enable sanitizers on Clang/GCC (`TSAN` is mutually exclusive with `ASAN`/`UBSAN`) |
| `SOS_NATIVE_CPU` | `OFF` | Enable `-mcpu=native` / `-march=native` on non-MSVC compilers |
| `SOS_LINUX_USE_LIBCXX` | `ON` (Linux) | Link `libc++` / `libc++abi` on Linux Clang to match Filament `v1.81.0` ABI |
| `SOS_FILAMENT_DIR` | `${CMAKE_BINARY_DIR}/_deps/filament` | Override path to a pre-extracted Filament SDK |
| `SOS_FILAMENT_VERSION` | `v1.81.0` | Filament release tag to auto-download if `SOS_FILAMENT_DIR` is absent |

### Running Test Suites

**Headless CTest suites (8/8, no GPU required):**
```sh
ctest --test-dir build --output-on-failure
```

| CTest Name | Executable | Coverage |
| --- | --- | --- |
| **`SosDeterminism`** | `SosTests` | Bit-exact seed routing, procedural terrain/biome/cave determinism, fixed clock, camera math, `FrameProfiler`/`FrameStatsTracker`, verbatim `JumpPad` compile-and-run |
| **`SosSimulation`** | `SosSimulationTests` | Multi-chunk streaming/eviction budgets, physics stability, pool/queue stress tests |
| **`SosScenes`** | `SosSceneTests` | EnTT lifecycle, O(1) UUID lookup, hierarchies, OBJ/glTF/texture/font loaders, `AssetPaths` sandboxing, `NavMesh`, particles/trails, `UiContext`/`UiDocument`, `SceneSerializer` |
| **`SosPhysics`** | `SosPhysicsTests` | Jolt rigid bodies, shapes, 32-bit layer masks, `CharacterVirtual`, 1:1 `TerrainAsset` `HeightFieldShape` + holes, raycasts/sweeps/overlaps, `NavMesh` crowd/serialization |
| **`SosAudio`** | `SosAudioTests` | `miniaudio` + `stb_vorbis` headless `noDevice` backend, `.ogg`/`.wav` playback, 3D spatialization, 5 mix buses, `ma_lpf_node`, PCM metering |
| **`SosEngineLink`** | `SosEngineLinkTests` | `SosEngineLib` link/ABI hygiene, `GltfManager` instancing/crossfade/sockets, `ModelLoader::extractGltfGeometry`, `AssetCache`, `ObjLoader` |
| **`SosEditor`** | `SosEditorTests` | Undo/Redo, gizmos, PIE snapshot round-trip, `.sosproj`/Assets/Prefabs/Materials, Effects, Terrain brushes, Visual UI Designer, `BehaviorRegistry`, `DataDrivenScene`, `ProjectExporter` |
| **`SosVerticalSlice`** | `VerticalSliceTests` | 48 end-to-end checks exercising all 15 vertical-slice features (terrain, foliage, static/rigged `.glb`, `CharacterController`, Jolt, `JumpPad`, `NavMesh`/`.sosnav`, raycasts, `.ogg` audio, `.ui.json`, C++20 scripts, save/load, Studio PIE, `ProjectExporter`) |

**GPU verification suite (`SosGpuTests`, requires Vulkan/Metal/OpenGL driver or `xvfb-run` + Mesa):**
```sh
cmake --build build --target SosGpuTests --parallel
xvfb-run -a ./build/SosGpuTests        # Vulkan (Metal on macOS, or Windows Vulkan)
xvfb-run -a ./build/SosGpuTests --gl   # OpenGL parity check
```
`SosGpuTests` runs 90+ frames across PBR, Toon, Wireframe, Solid, LookDev, Terrain, InstancedMesh, Particles, Trails, IBL, DebugDraw, Offscreen RenderTarget, and TrueType HUD text, validating GPU pixel readbacks and zero steady-state renderable rebuilds.

**CI:** [`.github/workflows/ci.yml`](.github/workflows/ci.yml) runs Release builds + all 8 CTest suites across **macOS Apple Silicon (`macos-latest`)**, **Windows x64 MSVC (`windows-2022`)**, and **Linux x64 Clang (`ubuntu-24.04`)**, plus `SosGpuTests` & `VerticalSliceGame --smoke-test` on Linux (`xvfb-run` + Mesa) and dedicated **Linux Clang ASan+UBSan** and **macOS ASan+UBSan & TSan** jobs.

---

## Repository Layout

```text
SOS-Engine/
├── assets/fonts/           # Bundled Roboto-Regular.ttf
├── cmake/
│   ├── Dependencies.cmake  # Filament v1.81.0 SDK, SDL3, Jolt, EnTT, GLM, JSON, spdlog, Recast, Tracy
│   └── FilamentMaterials.cmake
├── docs/
│   ├── guides/             # blender_to_sos_gltf, materials_and_shaders, game_project_workflow, architecture_and_threading
│   ├── perf/               # baseline-v2.md (+ archived v1 baselines)
│   ├── development/        # engineering_progress.md
│   ├── sos_v2_architecture_blueprint.pdf
│   └── sos_v2_phase0_6_implementation_plan.pdf
├── editor/                 # SOS Studio v2 (SosEditorLib + SosEditor)
├── examples/vertical_slice/# Playable 3D vertical-slice reference game & Studio PIE target
├── include/                # Public C++20 headers (ai, assets, audio, core, game, input, mesh, pcg, physics, platform, render, scene, world)
├── materials/              # 10 Filament .mat shader sources compiled by matc
├── runtime/                # Standalone SosRuntime entry point
├── src/                    # SosCore & SosEngineLib implementations
├── tests/                  # 7 headless CTest suites + SosGpuTests
├── third_party/
│   ├── miniaudio/          # miniaudio.h (v0.11.21) + stb_vorbis.c (v1.25)
│   └── stb/                # stb_image.h (v2.34) + stb_truetype.h (v1.28)
├── CMakeLists.txt
├── CMakePresets.json
├── LICENSE
└── THIRD_PARTY_NOTICES.md
```

---

## License & Third-Party Notices

SOS Engine Core is released under the **MIT License** — see [`LICENSE`](LICENSE).
All linked open-source libraries use permissive licenses (Apache 2.0, MIT, zlib, BSD 3-Clause, MIT-0, Public Domain); see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
