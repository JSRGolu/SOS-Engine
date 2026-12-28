# Game Project Workflow (SOS Studio, C++20 Behaviors & Export)

SOS Engine supports both visual assembly in **SOS Studio** (`SosEditor`) and pure C++20 code-first workflows—and combines them via **`add_sos_game_editor`** so custom C++20 gameplay behaviors run natively inside Studio Play-in-Editor (PIE) without any scripting VM.

---

## 1. Project Structure (`.sosproj`)

When you create a project via **File → New Project...** in SOS Studio, `ProjectWorkspace` initializes:

```text
MyGame/
├── MyGame.sosproj       # Project manifest (name, startup scene, recent scenes)
├── Assets/              # Models (.glb/.gltf/.obj), Textures, Audio (.ogg/.wav/.mp3/.flac), Materials (.sosmat.json)
├── Scenes/              # Authored scenes (.sos.json) + .sosterrain / .sosnav assets
├── Prefabs/             # Reusable entity subtrees (.sosprefab.json)
├── UI/                  # Declarative HUDs & menus (.ui.json)
└── Scripts/             # Custom C++20 Behavior headers/sources (.hpp / .cpp)
```

---

## 2. Authoring C++20 `Behavior` Classes & `PropertyBag`

Subclass `sos::Behavior` ([`Behavior.hpp`](../../include/scene/Behavior.hpp)) and override only the callbacks you need:

- `onStart()` / `onDestroy()` — lifecycle start and cleanup
- `onEnable()` / `onDisable()` — fires when `TagComponent::active` toggles
- `onUpdate(double dt)` / `onLateUpdate(double dt)` — variable render-rate pre-step and post-physics pass (camera follow, bone sockets)
- `onFixedUpdate(double fixedDt)` — deterministic 60 Hz physics/gameplay step
- `onCollisionEnter/Stay/Exit(Entity *other, ...)` — Jolt solid contact events (`ContactInfo{point, normal, impulse}`)
- `onTriggerEnter/Stay/Exit(Entity *other)` — Jolt trigger overlap events (`other` may be `nullptr` on exit if destroyed)

Register your behavior with `SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS` ([`BehaviorRegistry.hpp`](../../include/scene/BehaviorRegistry.hpp)) so SOS Studio's Inspector displays its behavior ID and default key/value properties automatically:

```cpp
// Scripts/RotatingCoin.hpp
#pragma once
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"

class RotatingCoin final : public sos::Behavior {
    float spinSpeed_ = 2.5f;

  public:
    RotatingCoin() = default;
    explicit RotatingCoin(const sos::BehaviorRegistry::PropertyMap &props) {
        sos::PropertyBag bag{&props};
        spinSpeed_ = bag.getFloat("spinSpeed", 2.5f);
    }

    void onUpdate(double dt) override {
        auto &tr = entity().transform();
        tr.rotation.y += spinSpeed_ * float(dt);
        tr.orientation.reset();
    }

    void onTriggerEnter(sos::Entity *other) override {
        if (!other || !other->has<sos::CharacterControllerComponent>())
            return;
        scene().audio.playAt("Assets/audio/coin.ogg", entity().transform().position, 0.8f);
        entity().destroy();
    }
};

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS("RotatingCoin", RotatingCoin, {{"spinSpeed", "2.5"}});
```

**Built-in `BehaviorRegistry` IDs:** `ScriptRules`, `Spinner`, `Floater`, `ThirdPersonMover`, `CharacterMover`, `PatrolAgent`.

---

## 3. Running Custom Behaviors Inside Studio PIE (`add_sos_game_editor`)

Because C++20 behaviors are statically compiled, SOS Engine provides the CMake macro `add_sos_game_editor` in [`CMakeLists.txt`](../../CMakeLists.txt) to build a project-specific Studio executable linking your `Scripts/` directly into `SosEditorLib`:

```cmake
cmake_minimum_required(VERSION 3.24)
project(MyGame VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SOS_BUILD_EDITOR ON CACHE BOOL "" FORCE)
add_subdirectory(SOS-Engine sos_engine_build)

# Builds MyGameEditor (full SOS Studio) with your custom C++20 behaviors linked in!
add_sos_game_editor(MyGameEditor
    SOURCES
        Scripts/MyBehaviors.cpp
)
```

1. Launch `MyGameEditor --project path/to/MyGame/MyGame.sosproj`.
2. Select an entity → **Inspector → Add Component → Script** → pick `"RotatingCoin"` from the `BehaviorRegistry` dropdown and tune `spinSpeed`.
3. Press **`F5`** to enter Play-in-Editor (`PieController` snapshots the scene in memory via `SceneSerializer`, enables `runtimeAttached` behaviors, runs Jolt + Detour + audio, and restores the exact edit-mode snapshot when you press **`F5`** again).

---

## 4. Authoring Scenes, Terrain, NavMesh & UI

- **Scenes (`.sos.json`):** `SceneSerializer::saveFile` / `loadFile` round-trips entities, parent-child hierarchies, lighting, post-processing presets, `CameraRig`, `MeshComponent`/`MaterialAsset`, `GltfModelComponent`, `TerrainComponent`, `ColliderComponent`, `RigidBodyComponent`, `CharacterControllerComponent`, `PointLightComponent`, `ReflectionProbeComponent`, `AudioSourceComponent`, `NavAgentComponent`, `ParticleEmitterComponent`, `TrailComponent`, and `ScriptComponent`.
- **Terrain (`.sosterrain`):** Sculpt heights, paint 4-layer splat weights, and paint holes in Studio's **Terrain** tab (`TerrainBrushTool`); saves compact binary `.sosterrain` files aligned 1:1 with Jolt `HeightFieldShape`.
- **NavMesh (`.sosnav`):** Bake via **View → Bake NavMesh** (`NavMesh::bakeFromScene`) or serialize binary tiles with `NavMesh::saveBinary` / `loadBinary`.
- **Declarative UI (`.ui.json`):** Design anchored HUDs and menus in Studio's **UI Designer** tab (`centerMode = UI`) with 1280×720, 1920×1080, and 390×844 mobile previews; bind live C++ state at runtime via `UiDocument` + `UiBindings` (supports hot-reload via `reloadIfModified`).

---

## 5. Exporting via `ProjectExporter` (**File → Export Game...**)

SOS Studio exports two production formats ([`ProjectExporter.cpp`](../../editor/src/ProjectExporter.cpp)):

1. **Standalone App (`ExportMode::StandaloneApp`):**
   - Packages `Assets/`, `Scenes/`, `Prefabs/`, `UI/`, `Scripts/`, `game.sos.json` (`GameManifest`), `materials/*.filamat`, `assets/fonts/`, `THIRD_PARTY_NOTICES.md`, and copies `SosRuntime` as `<GameTitle>` (`.exe` on Windows).
   - Ready to distribute and run directly with zero compiler required.
2. **C++20 CMake Project (`ExportMode::CppCMakeProject`):**
   - Generates `<GameTitle>_Cpp/` containing `CMakeLists.txt`, `src/CustomBehaviors.hpp` (auto-including `Scripts/*.hpp`), `src/main.cpp` (booting `game.sos.json` via `sos::DataDrivenScene` and `sos::GameHost`), and copies all project assets.
   - Configure and build with CMake to ship a native binary containing all custom C++20 `Behavior` classes.
