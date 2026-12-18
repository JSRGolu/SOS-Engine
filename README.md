# SOS Engine Core v2.0

**SOS Engine Core v2.0** is a **C++20** 3D game engine and **SOS Studio** IDE for desktop platforms (**Windows**, **macOS**, and **Linux**). Built on an industry-grade open-source foundation:

- **3D Rendering & Materials:** **Google Filament** (`Vulkan` / `Metal` / `OpenGL`), **`gltfio`** (glTF 2.0 `.glb`/`.gltf` + skeletal skinning & animation), **`iblprefilter`**, **`matc`** compiled `.filamat` shaders (PBR + Clearcoat + Stylized Toon + 4-layer Terrain + SDF UI), AgX / ACES tone mapping, GTAO/SSAO, SSR, DoF, TAA, and Bloom.
- **Physics:** **Jolt Physics** (`JPH::PhysicsSystem`, `CharacterVirtual`, `HeightFieldShape` aligned 1:1 with `TerrainAsset` `64/128/256/512` + `FLT_MAX` holes, layer-filtered raycasts/sweeps/overlaps).
- **ECS, Math & Serialization:** **EnTT**, **GLM**, **`nlohmann/json`**, **`spdlog`**, and optional **Tracy** profiling (`SOS_ENABLE_TRACY=ON`).
- **Audio & 3D AI:** **`miniaudio`** (WAV/MP3/FLAC/OGG, 3D spatialization, Doppler, 5 mix bus groups, `noDevice` headless mode) and **Recast & Detour** (`dtNavMesh` + `dtCrowd` multi-level 3D pathfinding).
- **Windowing, Input & Native Studio UI:** **SDL3** (`SdlWindow`, `SdlInput`, native file dialogs, gamepads) and **100% native SOS UI v2** with crisp **`Roboto-Regular.ttf`** TrueType kerning, Blender-style `Wire | Solid | LookDev | Render` viewport shading, 1-click Filament Look Presets (`Neutral Studio`, `Fall Guys (Stylized)`, `Realistic (Cinema)`), pure C++20 `BehaviorRegistry` (`SOS_REGISTER_BEHAVIOR`, `PropertyBag`, `CharacterMover`, `PatrolAgent`), and standalone/CMake game export (`SosRuntime`).

> **Note:** This engine is developed using generative AI.

---

## Table of Contents

- [CMake Library Targets](#cmake-library-targets)
- [Implemented Features](#implemented-features)
- [Quick Start](#quick-start)
- [Developer Guide](#developer-guide)
  - [1. Scenes, Entities, Hierarchies & Behaviors](#1-scenes-entities-hierarchies--behaviors)
  - [2. Windowing, Graphics Settings & Input Controls](#2-windowing-graphics-settings--input-controls)
  - [3. Materials, 6-Channel PBR & Transparency](#3-materials-6-channel-pbr--transparency)
  - [4. Importing 3D Models, Textures & Skeletal Animations](#4-importing-3d-models-textures--skeletal-animations)
  - [5. Lighting, Shadows, Reflections & Post-Processing](#5-lighting-shadows-reflections--post-processing)
  - [6. HDR Particles, 3D Ribbon Trails & Dynamic Atmosphere](#6-hdr-particles-3d-ribbon-trails--dynamic-atmosphere)
  - [7. Built-in 3D Audio Engine & DSP](#7-built-in-3d-audio-engine--dsp)
  - [8. Physics, Picking, Cameras & Hybrid UI v2 (Immediate-Mode + JSON)](#8-physics-picking-cameras--hybrid-ui-v2-immediate-mode--json)
  - [9. Streamed Procedural Worlds](#9-streamed-procedural-worlds)
- [Render Pipeline & Performance](#render-pipeline--performance)
- [Building & Running Engine Tests](#building--running-engine-tests)
- [Repository Layout](#repository-layout)
- [License](#license)

---

## CMake Library Targets

| Target | Purpose | Includes |
| --- | --- | --- |
| **`SosEngineLib`** | Full desktop application target | `SosCore`, **SDL3** window/input/dialogs, **Google Filament** + `gltfio` + `iblprefilter` renderer, `FilamentHudRenderer`, and **`miniaudio`** 3D audio engine |
| **`SosCore`** | Headless simulation, tooling, or server target | **EnTT** scene graph, **GLM** math, **`nlohmann/json`**, **`spdlog`**, **Jolt Physics**, **Recast & Detour** 3D NavMesh, `BehaviorRegistry`/`PropertyBag`/`SOS_REGISTER_BEHAVIOR`, `TerrainAsset`, `DataDrivenScene`, UI v2 core, and procedural world generation (no GPU/window required) |
| **`SosEditor` / `SosEditorLib`** | Standalone desktop **SOS Studio v2** IDE (`SOS_BUILD_EDITOR=ON`) | 100% native SOS UI v2 docked studio (`Roboto` font): Filament 3D Viewport (`Wire/Solid/LookDev/Render`) + Gizmos, Hierarchy, Inspector, Assets Window, Effects & Look Presets, Sculptable `64..512` Terrain Editor, 3D NavMesh/Jolt Debug Wireframes, Visual `.ui.json` Designer, `+ New C++ Behavior` stub generator, PIE, and Standalone/CMake Exporter |
| **`SosRuntime`** | Thin standalone game player (`SOS_BUILD_RUNTIME=ON`) | Links `SosEngineLib` only (zero editor code); boots `game.sos.json` packages exported from SOS Studio (`--manifest`, `--smoke-test`) |

---

## Implemented Features

### Scene & Runtime Architecture
- **Entity / Component Scene Model:** `Entity` with `O(1)` ID lookup (`Scene::find`), optional components (`Mesh`, `InstancedMesh`, `SkinnedMesh`, `ParticleEmitter`, `Trail`, `PointLight`, `ReflectionProbe`, `AudioSource`, `Collider`, `RigidBody`), and `SceneManager` for runtime scene switching.
- **Transform Hierarchies:** Dirty-flagged parent-child transforms (`setParent` / `clearParent`) with cycle rejection, cascade subtree destruction, and static-subtree caching.
- **Multi-Behavior Scripting & Keyframe Animation:** Attach multiple `Behavior` scripts per entity (`onStart`, `onUpdate`, `onFixedUpdate`, `onCollisionEnter`, `onTriggerEnter`), plus procedural/keyframe `Animator` clips.
- **Decoupled Simulation & High-Refresh Presentation:** Deterministic **60 Hz** `FixedClock` simulation with `FixedClock::alpha()` transform interpolation, independent of VSync or frame-cap rate.

### Rendering, Materials & Lighting (OpenGL 3.3 Core)
- **Linear HDR PBR Pipeline:** `RGBA16F` rendering with Cook-Torrance GGX specular/metallic shading, hardware **MSAA 2× / 4×**, post-tonemap **FXAA**, half-resolution depth **SSAO**, half-resolution **HDR bloom**, manual exposure, **Khronos PBR Neutral / ACES** tone mapping, color grading, and single-point sRGB display encoding.
- **6-Channel PBR Materials:** Base Color (sRGB), Tangent-Space Normal Map (screen-space cotangent TBN), Parallax Height Map (8-layer Steep Parallax Occlusion Mapping), Roughness / packed Metallic-Roughness, Material AO, and HDR Emissive Map, plus seed-driven procedural materials (`Stone`, `DirtRoad`, `Grass`, `CliffRock`, `Metal`) with auto-synthesized Sobel normal/height relief and world-space triplanar mapping.
- **Shadows, Lights & Reflections:** Up to **2 stabilized directional shadow cascades** with frustum-culled casters, up to **8 view-ranked local point lights & spotlights**, mipmapped HDR `SkyProbe` environment reflections, on-demand local `ReflectionProbeComponent` cubemaps, and half-resolution `GL_CLIP_DISTANCE0` planar water reflections.
- **Transparency Pipeline:** `AlphaMode::Opaque`, `AlphaMode::Mask` (alpha-tested cutouts casting **perforated shadows**), and back-to-front sorted `AlphaMode::Blend` supporting `BlendStyle::Alpha` (Fresnel sky-reflecting stained glass via `MaterialAsset::glass()`) and `BlendStyle::Additive` (glowing energy fields via `MaterialAsset::hologram()`).

### VFX, Trails & Dynamic Atmosphere
- **GPU-Instanced HDR Particle System:** Deterministic CPU simulation (`Point`, `Sphere`, `Box`, `Cone` emitters; world/local space; continuous rates + `emitBurst`; gravity/drag; floor bouncing; color/size/opacity/HDR-emission curves), 6 one-line presets (`fire`, `smoke`, `sparks`, `fireflies`, `rain`, `magicAura`), procedural mipmapped sprites (`SoftGlow`, `SmokePuff`, `Spark`, `Ring`), and GPU-instanced camera-facing or velocity-stretched billboards feeding HDR bloom.
- **3D Ribbon Trails:** `TrailComponent` samples moving entities (or animated skeleton bones) into camera-facing, tapered, color-graded HDR ribbon strips.
- **Dynamic Sky, Height Fog & 24h Time of Day:** Rayleigh/Mie horizon & sunset scattering, optional scrolling FBM sky clouds, twilight/night starfield & moon (synced live into `SkyProbe`), closed-form analytic exponential height fog with sun in-scattering, and `TimeOfDay::apply` / `TimeOfDayController`.

### Asset Import & Skeletal Animation
- **3D Model Formats:** Wavefront **`.obj` + `.mtl`** (fast zero-allocation pointer parser with `s 1`/`s off` area-weighted smooth normals and `d`/`Tr` opacity) and **glTF 2.0 (`.glb` / `.gltf`)** (meshes, UVs, PBR textures, `alphaMode`/`alphaCutoff`, node hierarchies, skins, and `STEP`/`LINEAR`/`CUBICSPLINE` animations).
- **Texture Formats:** **PNG, JPG, TGA, BMP, GIF, PSD** via `TextureLoader` (privately vendored `stb_image` v2.34 with `STBI_NEON` on ARM64, `STBI_MAX_DIMENSIONS` / pixel-budget DoS caps, and RAII cleanup — never exposed in public headers) with enforced sRGB (`loadAlbedo`) vs. linear (`loadLinear`) color spaces.
- **Skeletal Skinning, Sandboxed Paths & Deduplication:** Up to **128 bones** per skinned mesh uploaded via `BoneBlock` UBO (skinned in both color and shadow passes), `AnimationPlayer` with smooth SLERP cross-fading and `findNode(name)` bone attachment, weak-pointer `AssetCache` deduplication (enabling automatic GPU instancing), DAG/bounds-validated glTF loading, and bundle-safe, traversal-sandboxed `AssetPaths` (`resolveWithin`).

### Built-in 3D Audio Engine & DSP
- **100% In-House C++20 DSP:** 64-voice **48 kHz** (scalable up to 384 kHz) float32 stereo `AudioMixer` with 128-byte cache-line-aligned lock-free SPSC queues, zero heap allocations or `free()` calls on the audio thread, hardware FTZ/DAZ + `NaN`-safe DSP, 4-point Hermite resampling, micro-ramp click suppression, smart voice stealing, 5 mixing buses (`Master`, `Sfx`, `Music`, `Ambience`, `Ui`), per-voice Biquad filters, 8-comb/4-allpass algorithmic `StereoReverb` (`Room`, `Hall`, `Cave`, `Outdoor`), and a Master soft-knee limiter.
- **3D Spatialization & Synthesis:** Constant-power stereo panning, `InverseClamped` / `Linear` / `Exponential` attenuation, rear-hemisphere & distance air-absorption rolloff, Doppler pitch shifting, music cross-fading, zero-dependency `.wav` decoding (8/16/24/32-bit PCM & 32-bit float), procedural `SoundSynth`, and native CoreAudio / WASAPI / ALSA streaming.

### UI v2, HUD, Input & Live Settings (Hybrid Immediate-Mode + JSON)
- **Full-Autonomy 2D Renderer (`HudOverlay` & `HudCanvas`):** Single-pass OpenGL 3.3 Core batcher supporting the built-in crisp 5×8 ASCII bitmap font + 8 UI icons, **TrueType (`.ttf`/`.otf`) font atlases** (`FontLoader`/`FontAsset` via privately vendored `stb_truetype.h` with 2× HiDPI oversampling and word wrapping), **textured images & 9-slice panels** (reusing `TextureLoader`/`AssetCache` with automatic sRGB passthrough & vertical orientation), analytical SDF **rounded/bordered panels, circles, radial arcs (cooldowns/health rings), linear gradients, soft drop shadows**, **Z-ordered overlay layers** (`pushLayer`/`popLayer`), and Retina-aware `glScissor` clipping.
- **Composable Immediate-Mode Toolkit (`UiContext` & `Scene::drawUi`):** Responsive screen anchoring (`UiAnchor::TopLeft`..`BottomRight`/`Stretch`), `Interactive`/`Passive`/`FramelessPassive` panels, nested `VStack`/`HStack`/`Grid`/`ScrollArea` containers, scoped style stack (`pushTheme`/`pushFont`/`pushAccent`/`popTheme`) with 4 presets (`darkGlass`, `light`, `minimal`, `highContrast`), deferred `beginModal`/`beginPopup`/`UiToastQueue`/tooltips, **custom-widget escape hatch** (`ui.allocateRect` + `ui.interact` with hover/click/right-click/drag/focus/tooltip), and core widgets (`button`, `image`, `imageButton`, `toggle`, `checkbox`, `radioButton`, `slider`, `cycle`, `dropdown`, `tabs`, `textInput` with caret/clipboard, `progressBar`, `radialGauge`, `collapsingHeader`, `badge`, `wrappedText`, `keyBindButton`).
- **Optional Data-Driven JSON UI (`UiDocument` & `UiBindings`):** Load, serialize, and live-reload (`reloadIfModified`) declarative `.ui.json` screens & HUDs that render directly through `UiContext` — bind C++ callbacks, live values, visibility predicates, and embedded `"custom"` immediate-mode slots (`bindCustom`) in one unified pipeline, with path-traversal sandboxing.
- **Built-In Live Settings Overlay & Host Chrome Control (`SettingsMenu`, `SettingsCodec`, `GraphicsSettings::showHostBar`):** Press **`F1`** or **`Esc`** (or **`Pad Start`**) in any `GameHost` app to open the host-layered 4-tab Settings menu (**Graphics**, **Post**, **Audio**, **Controls**) with `.cfg` persistence; `Esc` cleanly arbitrates scene `textInput`/modals/popups first, and set `graphics.showHostBar = false` when a game wants 100% control over screen chrome.
- **Expanded Input, Text Entry & Gamepad (`InputMap` & `GameInput`):** Engine-owned `KeyCode`/`MouseButton`/`GamepadButton` actions (`input.actionPressed("Dash")`), Left/Right/Middle mouse transitions, scroll wheel, `sf::Event::TextEntered` & clipboard routing (suppressing gameplay hotkeys while typing), and cross-platform SFML `sf::Joystick` sticks & triggers.

### SOS Studio (Desktop Editor — Milestones 1–5)
- **100% Native SOS UI v2 Workspace (`SosEditor`):** Docked resizable panes (Hierarchy, Live HDR 3D Viewport + Translate/Rotate/Scale Gizmos + Orbit/Fly Camera, Inspector, Bottom Dock) with full command-pattern **Undo/Redo** (`Ctrl+Z`/`Ctrl+Y`) and **Play-in-Editor (PIE)** snapshot/restore.
- **Projects, Assets & Prefabs:** `.sosproj` workspace management, searchable folder/grid Assets Window with native drag-and-drop into the 3D viewport and material/audio slots, `.sosmat.json` materials, `.sosprefab.json` prefabs, and Console log.
- **Effects & Atmosphere Window:** 4-tab live editor for 24h Time-of-Day/Sky/Height Fog, Post-FX & Grading, live Edit-Mode Particles & 3D Ribbon Trails, and 5-bus Audio Mixer + Reverb deck.
- **Blank-Canvas Sculptable Terrain, Debug Wireframes & Visual UI Designer:** Unity/Unreal-style heightfield terrain (`65×65` to `513×513`) with live GPU patch streaming, 4-layer PBR splat painting + triplanar cliffs, GPU-instanced Foliage Scatter brush, one-click planar Water Plane, `.sosterrain` binary storage, 3D collider/light/audio/probe/frustum/NavGrid wireframes, and a virtual-resolution `.ui.json` Visual UI Designer.
- **Data-Driven Scripting & 1-Click Game Export (`SosRuntime` & `ProjectExporter`):** Attach deterministic `ScriptComponent` rules (`OnStart`, `OnUpdate`, `OnTimer`, `OnTriggerEnter`, `OnCollisionEnter`, `OnKeyPressed`) or C++ behaviors via `BehaviorRegistry`, then export via **File → Export Game...** into either a ready-to-run **Standalone App** (`<GameName>.exe` + `game.sos.json` + assets) or a clean **C++20 CMake Project**.

### Physics, AI Navigation, Serialization & Procedural Worlds (v0.3 M5)
- **3D Physics, OBBs & Volumetric Queries:** Oriented Box (OBB) 15-axis SAT + exact Segment-OBB capsule/ramp collision, symmetrical 32-bit `PhysicsLayer` bitmask filtering (`ColliderComponent::layer`/`mask`), full `onCollisionEnter/Stay/Exit` & `onTriggerEnter/Stay/Exit` lifecycle (including destroy-inside-trigger safety), OBB-aware `raycast`, exact Minkowski `sphereCast`, conservative-advancement `capsuleCast`, `overlapSphere`/`overlapBox`, and one-line third-person camera wall avoidance (`CameraRig::avoidCollisions = true`).
- **Deterministic AI Navigation (`NavGrid` & `NavAgent`):** Weighted 2D grid auto-baked from scene colliders/OBBs (`NavGrid::bakeFromScene`), dynamic runtime obstacle/door toggling (`markBoxObstacle`), bit-exact integer fixed-point A\* with corner-safe diagonals, line-of-sight string-pulling smoothing, and attachable `NavAgentBehavior` with crowd separation.
- **JSON Scene Serialization (`SceneSerializer`):** Zero-dependency human-readable JSON save/load for full `SceneLighting`, `PostSettings`, `CameraRig`, parent-child entity hierarchies, transforms, primitives, PBR/glass materials, colliders, rigid bodies, lights, probes, particles, and trails.
- **Culling, Batching & Telemetry:** Exact 6-plane frustum culling, automatic GPU instancing for shared `(mesh, material)` pairs, explicit `InstancedMeshComponent` for 10,000+ static props, UV-welded index buffers, distance/LOD culling, optional Z pre-pass, GPU-timed dynamic resolution scaling, and live `F3` CPU/GPU/audio telemetry.
- **Procedural Worlds:** Deterministic multi-biome Marching Cubes terrain streaming with caves, structures, flora scatter, isolated seed routing, and temporal epochs (`Scene::enableWorld`).

---

## Quick Start

### 1. Prerequisites

- **CMake 3.24+** and a **C++20** compiler (AppleClang / Clang / GCC / MSVC)
- Desktop **OpenGL 3.3 Core** driver (for windowed apps; headless `SosCore` needs no GPU)
- **SFML 2.6** (`window` and `system` components) — automatically fetched (checksum-verified `2.6.2`) if not already installed on the system. For offline builds, pass `-DFETCHCONTENT_SOURCE_DIR_SFML=/path/to/SFML-2.6.2`.

Platform notes:
- **macOS:** `xcode-select --install` and `brew install cmake` (uses native AppKit, OpenGL, and CoreAudio).
- **Windows:** Visual Studio 2022 with *Desktop development with C++* and Windows SDK (uses native Win32, OpenGL, and WASAPI).
- **Ubuntu / Debian:** `sudo apt install build-essential cmake libgl1-mesa-dev libx11-dev libxrandr-dev libxcursor-dev libudev-dev` (runtime-probes `libasound.so.2` for ALSA audio).

### 2. Project Layout

Keep your application code outside `SOS Engine Core/` so the engine can be updated cleanly:

```text
MyGame/
├── CMakeLists.txt
├── main.cpp
├── Assets/                  # Your .glb, .obj, .png, .wav files
└── SOS Engine Core/      # Copied or submoduled engine directory
```

### 3. `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.24)
project(MyGame LANGUAGES CXX)

add_subdirectory("SOS Engine Core" sos)

add_executable(MyGame main.cpp)
target_link_libraries(MyGame PRIVATE SosEngineLib)
```

Engine unit tests default to `OFF` when `SOS Engine Core` is included via `add_subdirectory`.

### 4. Minimal Application (`main.cpp`)

```cpp
#include "audio/SoundSynth.hpp"
#include "game/GameHost.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/SceneManager.hpp"
#include <array>
#include <string_view>

class Spin final : public sos::Behavior {
    void onUpdate(double dt) override {
        entity().transform.rotation.y += dt;
    }
};

class Workshop final : public sos::Scene {
    void build() override {
        using namespace sos;

        // Textured stone floor with procedural normal/height relief
        auto& floor = spawn("Floor", {0, -0.5, 0});
        floor.transform.scale = {8, 0.5, 8};
        floor.mesh = MeshComponent{PrimitiveFactory::createCube()};
        floor.mesh->material = MaterialAsset::stone({0.62, 0.65, 0.62});
        floor.collider = ColliderComponent{Shape::Box, floor.transform.scale};

        // Dynamic metallic cube with a glowing HDR fire emitter attached
        auto& cube = spawn("Cube", {0, 3.0, 0});
        cube.mesh = MeshComponent{PrimitiveFactory::createCube()};
        cube.mesh->material = MaterialAsset::metal({0.92, 0.68, 0.34}, 0.22f);
        cube.collider = ColliderComponent{Shape::Box, {1, 1, 1}};
        cube.body.emplace();
        cube.particles = ParticleEmitterComponent::fire(0.8f);
        cube.attach<Spin>();

        // Lighting, HDR bloom & 3D chime on launch
        lighting.sunDirection = {-0.8, 1.0, 0.4};
        lighting.cloudCoverage = 0.35f;
        lighting.post.bloom = true;

        const std::array<float, 3> chord{523.25f, 659.25f, 783.99f};
        audio.setReverb(ReverbPreset::Room);
        audio.playAt(SoundSynth::chime(chord, 0.8f, 0.45f), {0, 2, 0});

        cameraTarget = cube.id;
        rig.mode = CameraMode::ThirdPerson;
        rig.follow(cube.transform.position, 0);
    }

    void drawHud(sos::HudCanvas& hud) const override {
        hud.text(24, 24, "MY SOS APP", 2, {1.0, 0.94, 0.82});
    }
};

int main(int argc, char** argv) {
    sos::SceneManager scenes;
    scenes.add("Workshop", [] { return std::make_unique<Workshop>(); });

    sos::GraphicsSettings graphics;
    graphics.width = 1280;
    graphics.height = 720;
    graphics.highDpi = true;
    graphics.antialiasing = sos::Antialiasing::Msaa4;
    graphics.debugOverlay = true;

    bool smoke = argc == 2 && std::string_view(argv[1]) == "--smoke-test";
    return sos::GameHost{graphics}.run(scenes, smoke);
}
```

### 5. Build & Run

**macOS / Linux:**
```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target MyGame --parallel
./build/MyGame
```

**Windows (Visual Studio 2022):**
```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --target MyGame --config Release --parallel
.\build\Release\MyGame.exe
```

Pass `--smoke-test` to run an automated 90-frame HDR graphics check across render scales, AA modes, and scene reloads, then exit with status `0`.

---

## Developer Guide

### 1. Scenes, Entities, Hierarchies & Behaviors

Headers: [`Scene.hpp`](include/scene/Scene.hpp) · [`Entity.hpp`](include/scene/Entity.hpp) · [`Behavior.hpp`](include/scene/Behavior.hpp) · [`Animator.hpp`](include/scene/Animator.hpp) · [`SceneManager.hpp`](include/scene/SceneManager.hpp)

- Override `Scene::build()` to populate entities, `Scene::onUpdate(double dt)` for per-frame scene logic, and `Scene::drawHud(HudCanvas&)` for UI overlays.
- Persist entity IDs (`std::uint64_t`) across frames and resolve them in `O(1)` via `scene.find(id)` (never cache raw `Entity*` across destruction boundaries).
- Build articulated rigs with `child.setParent(parent.id)`. Calling `parent.destroy()` marks the entire subtree for end-of-tick cleanup.
- Attach any number of behaviors via `entity.attach<MyBehavior>(args...)` and retrieve them with `entity.getBehavior<MyBehavior>()`.

```cpp
auto& turret = spawn("Turret", {0, 1, 0});
auto& barrel = spawn("Barrel", {0, 0.4, -1.2});
barrel.setParent(turret.id); // Local offset relative to Turret
```

### 2. Windowing, Graphics Settings & Input Controls

Headers: [`GameHost.hpp`](include/game/GameHost.hpp) · [`GraphicsSettings.hpp`](include/render/GraphicsSettings.hpp) · [`GameInput.hpp`](include/game/GameInput.hpp) · [`FrameSize.hpp`](include/render/FrameSize.hpp)

`GameHost` maintains three explicit coordinate spaces via `FrameSize`:
1. **Window units** — mouse coordinates and HUD layout.
2. **Drawable pixels** — physical framebuffer size (including macOS Retina when `highDpi = true`).
3. **Scene pixels** — drawable pixels × `renderScale` (`1.0`, `0.85`, `0.75`, `0.5`, or `AutomaticScale`).

#### Reading `Scene::input`
`GameInput::lookX` and `GameInput::lookY` report **raw mouse delta in pixels** when captured in `CameraMode::FirstPerson`. Convert to radians using `cam.look(in.lookX, in.lookY)` (`0.0018` rad/px) or multiply explicitly by your desired sensitivity (e.g., `0.003` rad/px):

```cpp
constexpr double mouseSensitivity = 0.003;
auto& cam = scene().rig.camera;
cam.yaw = std::remainder(cam.yaw + scene().input.lookX * mouseSensitivity, 2.0 * sos::pi);
cam.pitch = std::clamp(cam.pitch - scene().input.lookY * mouseSensitivity, -1.42, 1.42);
```

#### Built-in `GameHost` Controls

| Input | Action |
| --- | --- |
| **W A S D / Arrows** | `input.movement.forward` / `right` |
| **Shift** | `input.movement.sprint` |
| **Space** | `input.jump` |
| **Mouse + Left-Click** | Capture look in First-Person (`lookX`/`lookY`), or `input.fire` in Third-Person / Top-Down |
| **Esc / F1** | Release captured mouse cursor & toggle built-in Live Settings menu |
| **E / T / V** | `input.interact` / `input.epoch` / `input.cameraToggle` |
| **1 – 9** | Switch registered scenes in `SceneManager` |
| **R** | Reload current scene |
| **F3 / Shift+F3** | Toggle live CPU/GPU/Audio telemetry overlay / cycle render scale (`100 → 85 → 75 → 50%`) *(when `debugOverlay = true`)* |
| **F4** | Cycle anti-aliasing (`OFF → MSAA 2X → MSAA 4X → FXAA`) *(when `debugOverlay = true`)* |

> **macOS note:** Keep window/scene titles passed to `SceneManager::add(...)` in plain ASCII (`-` instead of UTF-8 dashes) for SFML 2.6 Cocoa window title compatibility.

### 3. Materials, 6-Channel PBR & Transparency

Headers: [`MaterialAsset.hpp`](include/render/MaterialAsset.hpp) · [`MeshComponent.hpp`](include/scene/MeshComponent.hpp) · [`TextureCache.hpp`](include/render/TextureCache.hpp)

Every `MaterialAsset` supports **6 texture channels** (with automatic fallback to scalar values or procedural synthesis):

| Channel | Field | Color Space | Notes |
| --- | --- | --- | --- |
| Base Color + Alpha | `customAlbedo` | sRGB (`GL_SRGB8_ALPHA8`) | Alpha drives `AlphaMode::Mask` and `AlphaMode::Blend` |
| Normal Map | `customNormal` | Linear (`GL_RGBA8`) | Tangent-space via screen-space cotangent TBN (`normalStrength`) |
| Height Map | `customHeight` | Linear (`GL_RGBA8`) | 8-layer Steep Parallax Occlusion Mapping (`heightScale`) |
| Roughness / M-R | `customRoughness` | Linear (`GL_RGBA8`) | Set `metallicRoughnessPacked = true` for glTF-style packed G/B |
| Ambient Occlusion | `customAo` | Linear (`GL_RGBA8`) | Modulates diffuse & specular IBL (`aoStrength`) |
| Emissive Map | `customEmissive` | sRGB (`GL_SRGB8_ALPHA8`) | Multiplied by `emissiveColor`, feeds HDR bloom |

#### Built-in Material Presets & Transparency Modes

```cpp
// Procedural opaque PBR surfaces (with proceduralRelief normal/height synthesis)
auto stone = MaterialAsset::stone({0.72, 0.70, 0.66});
auto metal = MaterialAsset::metal({0.88, 0.84, 0.76}, /*roughness=*/0.18f);
auto water = MaterialAsset::water({0.10, 0.30, 0.40}); // Enables planar reflections

// Alpha-cutout foliage / ironwork lattice (casts perforated shadows!)
auto foliage = std::make_shared<MaterialAsset>();
foliage->customAlbedo = cache.texture("Assets/vine_rgba.png", /*srgb=*/true).value;
foliage->alphaMode = AlphaMode::Mask;
foliage->alphaCutoff = 0.45f;

// Back-to-front sorted translucent glass (with Fresnel grazing sky reflections)
auto rubyGlass = MaterialAsset::glass({0.95, 0.16, 0.22}, /*opacity=*/0.42f, /*roughness=*/0.08f);

// Additive HDR hologram (never clips behind glass; glows into bloom)
auto hologram = MaterialAsset::hologram({0.15, 0.92, 1.0}, /*emission=*/2.6f, /*opacity=*/0.45f);
```

### 4. Importing 3D Models, Textures & Skeletal Animations

Headers: [`ModelLoader.hpp`](include/assets/ModelLoader.hpp) · [`TextureLoader.hpp`](include/assets/TextureLoader.hpp) · [`AssetCache.hpp`](include/assets/AssetCache.hpp) · [`AssetPaths.hpp`](include/assets/AssetPaths.hpp) · [`AnimationPlayer.hpp`](include/scene/AnimationPlayer.hpp)

Use `AssetPaths::resourceRoot(argv[0])` to locate assets cleanly inside both loose directories and macOS `.app/Contents/Resources` bundles, and `AssetCache` so repeated spawns share one GPU mesh and auto-instance automatically:

```cpp
AssetCache cache;
auto root = AssetPaths::resourceRoot(argv[0]);

if (auto res = cache.model(AssetPaths::resolve(root, "Assets/hero.glb"))) {
    Entity& hero = res.value->spawnInto(*this, "Hero", {0, 0, -4});

    // Drive glTF skeletal or node animations with smooth SLERP cross-fading
    if (auto* anim = hero.getBehavior<AnimationPlayer>()) {
        anim->play("Run", /*loop=*/true, /*blendSeconds=*/0.2);

        // Attach a weapon, lantern, or ribbon trail directly to any skeleton bone
        if (Entity* hand = anim->findNode("Hand_R")) {
            auto& sword = spawn("Sword", {0, 0, 0});
            sword.setParent(hand->id);
        }
    }
}
```

Supported formats:
- **Models:** Wavefront `.obj` + `.mtl` (vertices, normals, UVs, smoothing groups `s 1`/`s off`, diffuse/normal/bump/roughness/emissive maps, `d`/`Tr` transparency) and glTF 2.0 `.glb` / `.gltf` (PBR materials, `alphaMode`/`alphaCutoff`, node trees, up to 128-bone skins, animation clips).
- **Textures:** `.png`, `.jpg`, `.tga`, `.bmp`, `.gif`, `.psd` (`TextureLoader::loadAlbedo` for sRGB, `TextureLoader::loadLinear` for normal/height/roughness/AO).

### 5. Lighting, Shadows, Reflections & Post-Processing

Headers: [`SceneLighting.hpp`](include/scene/SceneLighting.hpp) · [`PointLightComponent.hpp`](include/scene/PointLightComponent.hpp) · [`ReflectionProbeComponent.hpp`](include/scene/ReflectionProbeComponent.hpp) · [`PostSettings.hpp`](include/render/PostSettings.hpp)

- `lighting.sunDirection` points **toward** the sun.
- Set `lighting.shadowCascades = 2` (with `shadowResolution = 2048`, `shadowNearRange`, `shadowRange`) for sharp first-person shadows, or `1` for compact top-down scenes.
- Attach `PointLightComponent{{r, g, b}, intensity, radius}` or `PointLightComponent::spot(...)` to any entity; the renderer automatically ranks local lights by screen influence and binds the top 8.
- Attach `ReflectionProbeComponent` to capture a local `64×64` mipmapped HDR cubemap (set `dirty = true` to recapture after scene changes).
- Configure `lighting.post` for `exposure`, `toneMap` (`Neutral`, `Aces`, `None`), `bloom` (`bloomThreshold`, `bloomIntensity`), `ambientOcclusion` (SSAO), and color grading (`saturation`, `colorGain`, `colorLift`).

### 6. HDR Particles, 3D Ribbon Trails & Dynamic Atmosphere

Headers: [`ParticleEmitterComponent.hpp`](include/scene/ParticleEmitterComponent.hpp) · [`TrailComponent.hpp`](include/scene/TrailComponent.hpp) · [`TimeOfDay.hpp`](include/scene/TimeOfDay.hpp)

```cpp
// 1. One-line HDR particle presets: fire, smoke, sparks, fireflies, rain, magicAura
auto& torch = spawn("Torch", {3, 1.2, 0});
torch.particles = ParticleEmitterComponent::fire(1.2f);

// Instant bursts (e.g. explosions, impacts) with floor bounce & velocity stretching
auto& burst = spawn("Sparks", {0, 2, 0});
auto sp = ParticleEmitterComponent::sparks(500);
sp.rate = 0.f;
sp.bounceFloor = true;
sp.floorY = 0.05;
sp.stretchWithVelocity = true;
burst.particles = sp;
burst.particles->emitBurst(300);

// 2. Camera-facing glowing 3D ribbon trail on any moving entity or animated bone
auto& comet = spawn("Comet", {5, 3, 0});
comet.trail.emplace();
comet.trail->lifetime = 1.2f;
comet.trail->colorStart = {0.35, 0.95, 1.0};
comet.trail->colorEnd = {0.35, 0.18, 1.0};
comet.trail->emission = 4.8f;

// 3. Analytic exponential height fog + dynamic sky + 24h TimeOfDayController
lighting.cloudCoverage = 0.45f;
lighting.nightStars = true;
lighting.heightFogDensity = 0.06f;
lighting.heightFogBase = 0.0f;
lighting.heightFogFalloff = 0.22f;
spawn("Clock").attach<TimeOfDayController>(/*startHour=*/17.8, /*hoursPerMin=*/2.5);
```

### 7. Built-in 3D Audio Engine & DSP

Headers: [`SceneAudio.hpp`](include/scene/SceneAudio.hpp) · [`AudioSourceComponent.hpp`](include/scene/AudioSourceComponent.hpp) · [`AudioLoader.hpp`](include/audio/AudioLoader.hpp) · [`SoundSynth.hpp`](include/audio/SoundSynth.hpp) · [`AudioMixer.hpp`](include/audio/AudioMixer.hpp)

`Scene::audio` automatically tracks `Scene::rig.camera` as the 3D listener and synchronizes every `AudioSourceComponent` with its entity's `WorldTransform` (including Doppler velocity and automatic fade-out when an entity is destroyed):

```cpp
// Environment reverb & music cross-fade
audio.setReverb(ReverbPreset::Cave);
audio.playMusic(SoundSynth::ambienceBed(5.0f, 360.f, 82.4f, 0.16f), 0.4f, /*fadeSec=*/1.0f);

// Load a .wav file (8/16/24/32-bit PCM or 32-bit float, any sample rate -> resampled to 48 kHz)
auto footstep = AudioLoader::load("Assets/step.wav").value;
audio.playAt(footstep, {4, 0, -2}, /*volume=*/0.8f);

// Attach a looping 3D spatial source with Doppler and Biquad low-pass occlusion
auto& drone = spawn("Drone", {0, 3, -8});
AudioSourceComponent src;
src.clip = SoundSynth::tone(180.f, 2.0f, WaveShape::Saw, {}, 0.35f);
src.loop = true;
src.playOnStart = true;
src.dopplerFactor = 1.0f;
src.lowPassCutoff = 1200.f; // Optional muffled/occluded low-pass filter
drone.audioSource = src;
```

### 8. Physics, Picking, Cameras & Hybrid UI v2 (Immediate-Mode + JSON)

Headers: [`ColliderComponent.hpp`](include/scene/ColliderComponent.hpp) · [`RigidBodyComponent.hpp`](include/scene/RigidBodyComponent.hpp) · [`CharacterMotor.hpp`](include/game/CharacterMotor.hpp) · [`CameraRig.hpp`](include/render/CameraRig.hpp) · [`HudCanvas.hpp`](include/game/HudCanvas.hpp) · [`UiContext.hpp`](include/game/UiContext.hpp) · [`UiDocument.hpp`](include/game/UiDocument.hpp) · [`FontAsset.hpp`](include/assets/FontAsset.hpp)

- Attach `ColliderComponent` (`Shape::Box`, `Shape::Sphere`, `Shape::Capsule`) for static geometry, add `RigidBodyComponent` for dynamic simulation, or set `isTrigger = true` for overlap volumes.
- Override `Behavior::onCollisionEnter` / `onTriggerEnter` (and `Stay`/`Exit`) to react to contacts.
- Raycast from screen clicks or project 3D world markers onto the 2D HUD accurately at any render scale or Retina DPI:
  ```cpp
  Ray ray = rig.screenToWorldRay(input.mouseX, input.mouseY, input.width, input.height);
  if (auto hit = physics.raycast(*this, ray, 100.0)) {
      // hit->point, hit->normal, hit->entity (nullptr when hitting streamed terrain)
  }

  // Floating 3D health bar / nameplate over an entity
  if (auto sp = rig.worldToScreen(enemyPos + Vec3{0, 2.2, 0}, input.width, input.height); sp.visible) {
      hud.bar(sp.x - 32.f, sp.y - 8.f, 64.f, 8.f, enemyHpFrac, {0.92, 0.26, 0.24});
  }
  ```
- **Immediate-Mode UI (`Scene::drawUi(UiContext&)`):** Build responsive anchored HUDs, nested stacks/grids, custom TrueType fonts, textured buttons, modals, dropdowns, text inputs, radial gauges, or your own custom widgets via `ui.allocateRect` + `ui.interact`:
  ```cpp
  void drawUi(sos::UiContext& ui) override {
      if (ui.beginAnchoredPanel("Hud", sos::UiAnchor::TopLeft, 280, 130, 16, 16, "HERO",
                                sos::UiPanelMode::Passive)) {
          ui.progressBar("HP", hp / maxHp, {0.90, 0.26, 0.24}, "85 / 100");
          if (ui.beginHStack("Bar", 30.f)) {
              if (ui.button("INVENTORY", 0.f, true)) showBag = !showBag;
              ui.badge("LVL 7", {0.96, 0.68, 0.30});
              ui.endHStack();
          }
          ui.endPanel();
      }
      // Build any custom widget with built-in hit-testing, focus, drag & tooltips:
      auto slot = ui.allocateRect(120, 40);
      if (auto st = ui.interact("SkillWheel", slot); st.clicked) triggerSkill();
      ui.tooltip("Press or click to cast");
  }
  ```
- **Optional Data-Driven JSON UI (`UiDocument` & `UiBindings`):** Load declarative `.ui.json` screens/HUDs and bind C++ callbacks, live values, and embedded `"custom"` immediate-mode slots:
  ```cpp
  auto loaded = sos::UiDocument::loadFile("Assets/ui/hud.ui.json", &cache);
  sos::UiBindings bindings;
  bindings.bindFloat("hp_bar", &hpFraction);
  bindings.onClick("play_btn", [&] { startMatch(); });
  bindings.bindCustom("minimap_slot", [&](sos::UiContext& ui, sos::UiRect r) {
      drawMinimap(ui.canvas(), r);
  });
  // Inside Scene::drawUi(UiContext& ui):
  loaded.document->reloadIfModified(&cache); // Optional live hot-reload during dev
  loaded.document->draw(ui, bindings);
  ```
- Set `graphics.showHostBar = false` on `GraphicsSettings` to hide `GameHost`'s bottom selector strip when your game provides its own full-screen menus and HUD.

### 9. Streamed Procedural Worlds

Headers: [`ProceduralWorld.hpp`](include/scene/ProceduralWorld.hpp) · [`ChunkStreamer.hpp`](include/world/ChunkStreamer.hpp) · [`SeedRouter.hpp`](include/core/SeedRouter.hpp)

Call `enableWorld(seeds, radiusChunks, budgetPerTick)` inside `Scene::build()` to stream deterministic multi-biome Marching Cubes terrain around the camera, complete with caves, structures, flora scatter, and colliders. Call `procedural->nextEpoch()` to evolve the world across temporal epochs.

---

## Render Pipeline & Performance

`Renderer` executes a deterministic **6-stage scene pass** followed by linear HDR post-processing:

```text
1. Shadow Pass            (1-2 stabilized cascades, frustum-culled casters, AlphaMode::Mask perforated shadows)
2. Depth Pre-Pass         (optional Z-only pre-pass when GraphicsSettings::depthPrePass = true)
3. Opaque + Cutout PBR    (front-to-back sorted, auto-instanced, 6-channel PBR + 128-bone GPU skinning)
4. Dynamic Sky            (drawn at z = 1.0 with GL_LEQUAL for Early-Z sky rejection over opaque pixels)
5. Translucent PBR        (back-to-front sorted glass & additive holograms, depth-read / no depth-write)
6. HDR Particles & Trails (GPU-instanced camera-facing / velocity-stretched billboards + 3D ribbon strips)
7. PresentPass + HUD      (MSAA resolve -> SSAO -> Bloom -> Tone Map -> sRGB -> FXAA -> Upscale -> Native HUD)
```

### Key Optimization Architecture
- **Uniform Buffer Objects:** Per-frame camera, lighting, cascade, local light, height fog, and sky parameters upload once in a 688-byte `std140` `FrameBlock` (UBO binding `0`), and skeletal palettes upload in an 8 KB `BoneBlock` (UBO binding `1`).
- **Automatic & Explicit Instancing:** Entities sharing `(mesh, material)` merge automatically into orphaned streaming instance VBO draws (`glDrawElementsInstanced`), and `InstancedMeshComponent` clusters 10,000+ static props into 64-instance frustum-culled batches.
- **Mesh Welding:** `GpuMesh::uploadWelded` deduplicates vertices (position, normal, color, UV, skin joints/weights) into indexed triangle buffers.
- **Benchmarks:** Documented Apple M4 performance baselines live in [`docs/perf/baseline-A.md`](docs/perf/baseline-A.md), [`docs/perf/baseline-BE.md`](docs/perf/baseline-BE.md), and [`docs/perf/baseline-v0.3-M1.md`](docs/perf/baseline-v0.3-M1.md) (e.g., 5,000 regular PBR entities in 7 draw calls at `3.13 ms`; 20,000 instanced forest props in 9 draw calls at `4.19 ms`). Visual lighting comparisons live in [`docs/lighting/before.png`](docs/lighting/before.png) and [`docs/lighting/after.png`](docs/lighting/after.png).

---

## Building & Running Engine Tests

When building `SOS Engine Core` as a top-level CMake project, headless regression suites are enabled automatically (`SOS_BUILD_TESTS=ON`):

```sh
cmake -S "SOS Engine Core" -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

### Headless CTest Suites (No GPU Required)

| Suite | Coverage |
| --- | --- |
| **`SosDeterminism`** | Bit-exact seed isolation, repeatable terrain/biome/cave generation, chunk seam parity, physics stability, camera basis, fixed clock, and temporal replay |
| **`SosSimulation`** | Repeated multi-chunk movement, streaming/eviction budgets, physics impulses, and pool/queue bounds stress tests |
| **`SosScenes`** | Entity/behavior lifecycle, `O(1)` lookup, parent-child hierarchy caching & cascade destroy, re-entrancy-safe `Scene::clear()`, `Quat`/`Mat4`, `Animator`, `TextureLoader` (sRGB/linear), `FontLoader` (TrueType `.ttf` baking & `wrapText`), `ObjLoader` (`.obj`/`.mtl` + `d`/`Tr`), `GltfLoader` (`.glb` PBR, `alphaMode`, skeletons, animations, cyclic-node & bounds rejection), `AnimationPlayer` SLERP cross-fading & bone matrices, `AssetCache`, `AssetPaths::resolveWithin` traversal sandboxing, `ParticleEmitterComponent` determinism/bursts/bounce/presets, `TrailComponent`, `TimeOfDay`, `Frustum`, raycasts, `CameraRig::worldToScreen`, `UiContext` anchors/stacks/grids/modals/dropdowns/`textInput`/`interact()`, `UiDocument` JSON parse/serialize/bindings/security/`reloadIfModified`, `Projection`/`FrameSize`/`DynamicScaler`, and streamed-scene disposal |
| **`SosAudio`** | Offline WAV (8/16/24/32-bit float + malformed-chunk/NaN safety) decoding, `SoundSynth`, `AssetCache::sound`, 44.1→48 kHz Hermite resampling, 3D panning/attenuation/air-absorption, Doppler shifts, Cave & 96 kHz reverb tails, per-voice Biquad filtering, bus mute isolation, 64-voice stealing, Master soft limiter, SPSC RT-safety, and `SceneAudio`/`AudioSourceComponent` lifecycle |
| **`SosEngineLink`** | Headless compile/link smoke test for `SosEngineLib` platform backends (`AudioDevice`, `GameHost`, `FrameSize`, `NOMINMAX` hygiene, and stack-footprint bounds) |
| **`SosEditor`** | Headless Studio suite covering Undo/Redo, Gizmo math, PIE snapshot round-trip, `.sosproj`/Assets/Prefabs/Materials, M3 Effects/Audio, M4 Terrain/DebugVis/UiDesigner, and M5 `BehaviorRegistry`/`ScriptBehavior`/`DataDrivenScene`/`ProjectExporter` |

### Launching SOS Studio & Standalone Runtime
```powershell
.\build\Release\SosEditor.exe                  # Launch SOS Studio desktop IDE
.\build\Release\SosEditor.exe --smoke-test     # 60-frame GPU smoke verification
.\build\Release\SosRuntime.exe --manifest path\to\game.sos.json --smoke-test
```

### CMake Build Options & Sanitizers

| Option | Default | Purpose |
| --- | --- | --- |
| `SOS_BUILD_TESTS` | `ON` (top-level) | Build headless CTest suites and optional native GPU/input targets |
| `SOS_ENABLE_WARNINGS` | `ON` (top-level) | Enable `-Wall -Wextra` (Clang/GCC) or `/W4 /permissive- /Zc:__cplusplus /utf-8` (MSVC) |
| `SOS_ENABLE_IPO` | `OFF` | Enable Link-Time Optimization (IPO/LTO) for `Release`/`RelWithDebInfo` builds |
| `SOS_ENABLE_ASAN` | `OFF` | Enable AddressSanitizer (Clang/GCC) |
| `SOS_ENABLE_UBSAN` | `OFF` | Enable UndefinedBehaviorSanitizer (Clang/GCC) |
| `SOS_ENABLE_TSAN` | `OFF` | Enable ThreadSanitizer (Clang/GCC; mutually exclusive with ASan/UBSan) |
| `SOS_NATIVE_CPU` | `OFF` | Tune for local CPU (`-mcpu=native` on ARM64, `-march=native` on x86) |

Example sanitizer verification on macOS Apple Silicon:

```sh
cmake -S "SOS Engine Core" -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DSOS_ENABLE_ASAN=ON -DSOS_ENABLE_UBSAN=ON
cmake --build build-asan --parallel
ctest --test-dir build-asan --output-on-failure
```

### Continuous Integration (3-OS Matrix)

[`.github/workflows/ci.yml`](.github/workflows/ci.yml) automatically builds `SosCore`, `SosEngineLib`, and all test targets and runs the headless CTest suites on **macOS Apple Silicon (`macos-15`)**, **Windows x64 MSVC (`windows-2022`)**, and **Linux x64 GCC (`ubuntu-24.04`)**, plus dedicated macOS **ASan + UBSan** and **TSan** jobs.

### Optional Native GPU & Input Suites

Build and run `SosGpuTests` explicitly on a desktop with an OpenGL 3.3 Core driver:

```sh
cmake --build build --target SosGpuTests --parallel
./build/SosGpuTests
```

`SosGpuTests` verifies framebuffer readbacks for shadows, moving lights, picking across `100/85/75/50%` scales & 2× DPI, native HUD sharpness, 200-resize churn, HDR/sRGB ramp, MSAA/FXAA, procedural PBR, bloom, 2-cascade shadows, reflection probes, planar water, SSAO, frustum culling, auto-instancing, culling/winding, depth pre-pass, UV-mapped OBJ, Normal/Parallax/Emissive maps, GPU skeletal skinning & skinned shadows, Alpha-Cutout perforated shadows, back-to-front sorted glass, 2,000 instanced HDR particles in 1 batch, 3D ribbon trails, analytic height fog & dynamic sky, UI v2 textured images & 9-slice (sRGB passthrough & `topDown` orientation), TrueType `FontAsset` rendering, SDF circles/radial arcs/gradients/shadows, Z-layer isolation, **0 live GL objects after shutdown** (`glIs*` driver queries), native audio output lifecycle, and a 90-frame `GameHost` smoke test.

On macOS, `SosMouseTests` and `SosWindowKeysTests` are also available as optional targets.

---

## Repository Layout

```text
SOS Engine Core/
├── .github/workflows/ci.yml # 3-OS CI matrix (macOS ARM64, Windows MSVC, Linux GCC + Sanitizers)
├── CMakeLists.txt           # SosCore, SosEngineLib, sanitizer/LTO options, and test targets
├── include/
│   ├── assets/              # AssetCache, AssetPaths, FontAsset/FontLoader, ModelAsset, ModelLoader, TextureLoader
│   ├── audio/               # AudioClip, AudioDevice, AudioDsp, AudioLoader, AudioMixer, SoundSynth
│   ├── core/                # Math (Vec3/Quat/Mat4), FixedClock, WorldState, SeedRouter, EventQueue
│   ├── game/                # GameHost, GameInput, CharacterMotor, HudCanvas, UiContext, UiDocument, SettingsMenu, ...
│   ├── input/               # GameWindowInput, RelativeMouse, MovementKeys, Command, InputMap
│   ├── mesh/                # PrimitiveFactory, MarchingCubes, ChunkMesher
│   ├── pcg/                 # Biome/Terrain/Cave/Structure/Flora generators, Noise, TemporalEngine
│   ├── physics/             # PhysicsEngine, CollisionWorld, RigidBody, Solver, Ray
│   ├── player/              # FirstPersonController, PlayerState
│   ├── render/              # Renderer, MaterialAsset, GraphicsSettings, PostSettings, Frustum, SkyProbe, ...
│   ├── scene/               # Scene, Entity, Behavior, AnimationPlayer, ParticleEmitter, Trail, TimeOfDay, ...
│   └── world/               # ChunkStreamer
├── src/                     # Implementations matching include/ (plus platform AudioDevice/Mouse/Surface)
├── editor/                  # SOS Studio IDE (SosEditorLib + SosEditor)
├── runtime/                 # Thin standalone SosRuntime executable (zero editor code)
├── third_party/             # Privately vendored stb_image.h & stb_truetype.h (internal only, never in public headers)
├── tests/                   # Headless CTests + SosGpuTests + macOS input suites
└── docs/                    # Lighting comparisons (docs/lighting/) and Apple M4 benchmarks (docs/perf/)
```

---

## License

SOS Engine Core is distributed under the [MIT License](LICENSE). Retain the copyright and license notice when redistributing the engine. SFML carries its own license.
