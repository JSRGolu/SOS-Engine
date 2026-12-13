# SOS Studio — Milestone 1 Design Specification

**Date:** 2026-12-14
**Scope:** Milestone 1 (Studio Shell, Docked HDR 3D Scene Viewport, 3D Transform Gizmos, Hierarchy Window, Inspector Window, Undo/Redo, Save/Load, Play-in-Editor)
**UI Stack:** 100% Native SOS UI v2 (`HudCanvas` + `UiContext` + `HudOverlay`) — zero new third-party dependencies.
**Target Engine:** `SosEngineCore` (`namespace sos`, C++20, OpenGL 3.3 Core, SFML 2.6 window/system).

---

## 1. Goals & Non-Goals

### Goals (Milestone 1)
1. Deliver a standalone desktop game editor executable **`SosEditor`** that launches directly into a full docked multi-pane studio workspace built 100% natively on SOS UI v2.
2. Render the live linear-HDR PBR 3D scene (with shadows, sky, bloom, SSAO, FXAA/MSAA, particles, trails) inside a resizable docked **Scene Viewport** with **zero 1-frame resize lag**, full HiDPI/Retina sharpness, and **zero OpenGL object leaks**.
3. Provide complete interactive scene authoring:
   - Orbit / Pan / Zoom / RMB+WASD Fly-Cam navigation + `F` Focus Selected.
   - Click-to-select meshes (including collider-less entities, scaled meshes, instanced/skinned meshes) and helper icons (lights, probes, audio, particles, empties).
   - Interactive 3D **Translate (`W`)**, **Rotate (`E`)**, and **Scale (`R`)** gizmos in **World** or **Local** space with optional **Grid Snap (`G`)** and world ground grid.
   - **Hierarchy Window** (tree, search, create primitives/lights/probes/particles/empties, rename, duplicate, reparent keeping world transform, delete subtree).
   - **Inspector Window** (Transform, Mesh & Procedural/Scalar PBR Material, Point/Spot Light, Collider, RigidBody, Reflection Probe, Particle Emitter preset/core controls, component Add/Remove, plus Scene CameraRig & Lighting view when nothing is selected).
   - Full **Undo / Redo** (`Ctrl+Z` / `Ctrl+Y`, 128-deep coalesced command stack with entity ID preservation across delete/undo).
   - **Scene File I/O** (`New`, `Open`, `Save`, `Save As` via native OS dialogs on Windows/macOS and modal fallback, plus unsaved-changes confirmation modal).
   - **Play-in-Editor (PIE):** `Play`, `Pause`, `Step (1/60s)`, `Stop` with full ID-preserving state snapshot/restore, audio teardown, and viewport-local game input routing.
4. Preserve clean library boundaries: `SosCore` remains 100% headless; `SosEditorLib` is 100% headless and tested by a new **`SosEditorTests`** CTest target; shipped games linking `SosEngineLib` carry zero editor code.

### Explicit Non-Goals (Deferred to M2–M5)
- Assets Window, `.sosproj` workspace management, `.glb`/`.obj` import browser, drag-to-spawn, and `.sosprefab` library (**M2**).
- Dedicated Effects & Atmosphere Window (24h TimeOfDay scrubber, live Edit-Mode particle/trail stepping, Audio/Reverb Deck) (**M3**).
- Visual `.ui.json` Designer, 3D Physics/NavGrid wireframe overlays, Procedural World Editor (**M4**).
- Visual/scripted behaviors and standalone `SosRuntime` / CMake game export (**M5**).
- Multi-entity selection (M1 focuses on single-entity selection with clean architecture ready to extend to multi-select).

---

## 2. Repository Layout & CMake Targets

Add a top-level CMake option in [CMakeLists.txt](file:///d:/Work/Starta-Engine-Core/CMakeLists.txt):
```cmake
option(SOS_BUILD_EDITOR "Build SOS Studio desktop editor" ${PROJECT_IS_TOP_LEVEL})
```

### Target Graph
| Target | Kind | Links | Purpose |
|---|---|---|---|
| `SosCore` | STATIC | `Threads::Threads` | Existing headless core + minimal M1 engine upgrades (no GL/SFML) |
| `SosEngineLib` | STATIC | `SosCore`, `sfml-window`, `sfml-system`, `OpenGL::GL`, OS audio/window libs | Existing GPU/window runtime + offscreen `PresentPass`, `ExternalTexture` HUD, `DebugDraw` pass |
| `SosEditorLib` | STATIC | `SosCore` **only** | 100% headless editor model, UndoStack, ViewportPicker, GizmoController, EditorCamera, PieController, Studio panels |
| `SosEditor` | EXECUTABLE | `SosEditorLib`, `SosEngineLib` (`+ comdlg32` on `WIN32`) | Desktop Studio application (`--open <path>`, `--smoke-test`) |
| `SosEditorTests` | EXECUTABLE (CTest `SosEditor`) | `SosEditorLib` | Headless regression suite for all M1 editor logic & UI layout |
| `SosGpuTests` | EXECUTABLE (`EXCLUDE_FROM_ALL`) | `SosEngineLib` | Extended with M1 GPU lifetime, alpha-channel, external-texture & debug-draw checks |

### New Directory Structure (`editor/`)
```text
editor/
├── include/editor/
│   ├── EditorState.hpp       # EditorMode, GizmoTool, GizmoSpace, EditorState, EditorScene
│   ├── UndoStack.hpp         # EditorCommand base, UndoStack, M1 concrete commands
│   ├── EditorCamera.hpp      # Orbit / Pan / Zoom / RMB+WASD Fly-Cam & Focus framing
│   ├── ViewportPicker.hpp    # Raycast picking for meshes (inverseAffine + Möller-Trumbore) & icons
│   ├── GizmoController.hpp   # 3D Translate/Rotate/Scale gizmo hit-test, drag math & DebugDraw emission
│   ├── PieController.hpp     # Play / Pause / Step / Stop snapshot lifecycle
│   ├── EditorPanels.hpp      # Headless SOS UI v2 rendering for MenuBar, Toolbar, Hierarchy, Inspector, StatusBar, Modals
│   └── FileDialog.hpp        # Cross-platform native Open/Save file picker interface
└── src/
    ├── EditorState.cpp
    ├── UndoStack.cpp
    ├── EditorCamera.cpp
    ├── ViewportPicker.cpp
    ├── GizmoController.cpp
    ├── PieController.cpp
    ├── EditorPanels.cpp
    ├── EditorApp.hpp / EditorApp.cpp   # SFML + OpenGL 3.3 Core studio loop, input routing, --smoke-test
    ├── FileDialogWin.cpp               # WIN32 comdlg32 UTF-8/UTF-16 dialog (OFN_NOCHANGEDIR)
    ├── FileDialogMac.mm                # macOS AppKit NSOpenPanel/NSSavePanel
    ├── FileDialogFallback.cpp          # Linux/headless no-op returning std::nullopt (triggers in-app path modal)
    └── main.cpp
```

---

## 3. Core Engine Upgrades Required by Milestone 1

Every engine change below is strictly additive or fixes a verified bug, keeping all 5 existing CTest suites and `SosGpuTests` 100% green and backward-compatible.

### 3.1 `Mat4::transformVector` (`SosCore`)
In [include/core/Math.hpp](file:///d:/Work/Starta-Engine-Core/include/core/Math.hpp#L128-L133), add:
```cpp
Vec3 transformVector(Vec3 v) const {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z,
            m[1] * v.x + m[5] * v.y + m[9] * v.z,
            m[2] * v.x + m[6] * v.y + m[10] * v.z};
}
```
Used by `ViewportPicker` and `GizmoController` to transform ray directions and deltas cleanly by `inverseAffine()`.

### 3.2 Entity ID Preservation & Immediate Destruction (`SosCore`)
In [include/scene/Scene.hpp](file:///d:/Work/Starta-Engine-Core/include/scene/Scene.hpp) and [src/scene/Scene.cpp](file:///d:/Work/Starta-Engine-Core/src/scene/Scene.cpp):
- `Entity &spawnWithId(std::uint64_t id, std::string name, Vec3 position = {});`
  - Throws `std::invalid_argument` if `id == 0` or `idIndex.contains(id)`.
  - Inserts into `objects` & `idIndex` with exact `id`, sets `next = std::max(next, id + 1)`.
- `std::uint64_t nextEntityId() const { return next; }`
- `void setNextEntityId(std::uint64_t nextId);` — ensures `next` is strictly greater than any existing live entity ID.
- `void flushDestroyed();` — runs `compactDead()` immediately if `dispatchDepth == 0` (so Edit Mode deletions remove dead entities from `objects` and `idIndex` right away without waiting for `Scene::tick()`).

In [include/render/CameraRig.hpp](file:///d:/Work/Starta-Engine-Core/include/render/CameraRig.hpp):
- `void resetFollowState() { initialized = false; activeDistance = -1.0; }` — called on PIE Stop so camera smoothing starts fresh.

In [include/render/Projection.hpp](file:///d:/Work/Starta-Engine-Core/include/render/Projection.hpp):
- Append `double nearPlane = 0.08, farPlane = 1000.0;` after `depthBias` (default-initialized so existing callers remain source-compatible), populated by `Projection::perspective(focal, nearPlane, farPlane)`, plus `double verticalFovDegrees() const` and `static double focalFromFovDegrees(double deg)` so Inspector FOV/Near/Far editing and `SceneSerializer` round-trip are 100% lossless without float-precision drift.

### 3.3 `SceneSerializer` Bug Fixes & Subtree / ID-Preserving APIs (`SosCore`)
In [include/scene/SceneSerializer.hpp](file:///d:/Work/Starta-Engine-Core/include/scene/SceneSerializer.hpp) and [src/scene/SceneSerializer.cpp](file:///d:/Work/Starta-Engine-Core/src/scene/SceneSerializer.cpp):
1. **UTF-8 Windows Path Fix:** Update `saveFile()` to open `std::ofstream(AssetPaths::utf8ToPath(path), std::ios::binary | std::ios::trunc)`.
2. **Exact 64-Bit Integer Parsing:** Extend `JsonVal` so unsigned integers parse losslessly into `std::uint64_t` (fixing `ParticleEmitterComponent::seed` 53-bit `double` truncation).
3. **Guard `clearExisting == false`:** Only apply top-level `"lighting"` and `"camera"` sections when `clearExisting == true`.
4. **ID-Preserving Snapshot Overload:**
   - Emit `"nextEntityId": scene.nextEntityId()` in `serialize(const Scene &)`.
   - Add `SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting, bool preserveIds);` (keep existing 3-argument overload forwarding `preserveIds = false`).
   - When `preserveIds == true` and `oldId != 0`, call `scene.spawnWithId(oldId, ...)` and after loading entities, call `scene.setNextEntityId(savedNextId)` if present.
5. **Entity Subtree Serialization (for Duplicate, Delete-Undo, and M2 Prefabs):**
   - `std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId);` — serializes `rootId` and all descendants (parent-before-child BFS/DFS order) as a JSON object `{"version": 1, "rootId": ..., "entities": [...]}` with all existing component fields.
   - `std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene, std::uint64_t overrideParentId, bool preserveIds = false);` — spawns the root and descendants (using `spawnWithId` when `preserveIds == true`, or fresh IDs when `false`), wires internal parent links, attaches the root under `overrideParentId` (if non-zero and valid), and returns the spawned root ID (or `0` on failure).
6. **Complete Lossless Round-Trip for All M1-Editable Fields & Presets:**
   - `CameraRig`: serialize/deserialize `projection` (`focal`, `nearPlane`, `farPlane`), `pivotOffset`, `pullInSpeed`, `recoverSpeed`.
   - `MeshComponent`: serialize/deserialize `maxDrawDistance`, `shadowMaxDistance`.
   - `ParticleEmitterComponent`: serialize/deserialize `stretchFactor`, `rotationSpeedMin`, `rotationSpeedMax`, `localOffset` (ensuring `fire()`, `smoke()`, `sparks()`, `rain()` presets round-trip 100% losslessly across Undo, Save/Load, and PIE Stop).
   - `SceneLighting`: serialize/deserialize `planarReflectionInterval`.
   - *(Note: Custom image texture paths (`customAlbedo`..`customEmissive`), `metallicRoughnessPacked`, and `AudioSourceComponent` clip paths are deferred to M2/M3 alongside asset provenance metadata.)*

### 3.4 `PresentPass::runToTexture` & Alpha-Channel Fix (`SosEngineLib`)
In [include/render/PresentPass.hpp](file:///d:/Work/Starta-Engine-Core/include/render/PresentPass.hpp) and [src/render/PresentPass.cpp](file:///d:/Work/Starta-Engine-Core/src/render/PresentPass.cpp):
1. **Alpha Fix in `compositeFS`:** Add `uniform int writeLumaAlpha;` and change line 60 to:
   ```glsl
   pixel = vec4(srgb, writeLumaAlpha != 0 ? luma : 1.0);
   ```
   Pass `composite.integer("writeLumaAlpha", fxaa ? 1 : 0);`. When `fxaa == true`, `ldrSurface` stores luma in alpha for `fxaaFS` (which outputs `vec4(result, 1.0)`). When `fxaa == false`, the final display target receives `alpha = 1.0` so dark pixels never turn transparent when composited by `HudOverlay`.
2. **Offscreen Display Surface:**
   - Add member `Surface displaySurface;` (RGBA8), released in `~PresentPass()` and counted in `bytes()`.
   - Add:
     ```cpp
     GLuint runToTexture(const RenderTarget &source, const FrameSize &frame,
                         const Projection &projection, const PostSettings &post, bool fxaa);
     void releaseOutput();
     ```
   - `runToTexture()` calls `ensureSurface(displaySurface, frame.drawable, false)`, calls `run(source, displaySurface.fbo, frame, projection, post, fxaa)`, and returns `displaySurface.tex`.

### 3.5 Non-Owning External Texture Slots (`HudCanvas` + `HudOverlay`)
- In [include/game/HudCanvas.hpp](file:///d:/Work/Starta-Engine-Core/include/game/HudCanvas.hpp):
  - Add `ExternalTexture` to `HudItemKind`.
  - Add `std::uint32_t externalSlot = 0;` to `HudCanvas::Item`.
  - Add `void externalTexture(float x, float y, float w, float h, std::uint32_t slotId, float radius = 0.f, float u0 = 0.f, float v0 = 0.f, float u1 = 1.f, float v1 = 1.f);`.
- In [include/render/HudOverlay.hpp](file:///d:/Work/Starta-Engine-Core/include/render/HudOverlay.hpp) and [src/render/HudOverlay.cpp](file:///d:/Work/Starta-Engine-Core/src/render/HudOverlay.cpp):
  - Add `std::unordered_map<std::uint32_t, GLuint> externalTextures;` (strictly **non-owning** — never deleted by `HudOverlay`).
  - Add `void bindExternalTexture(std::uint32_t slotId, GLuint glHandle);` and `void clearExternalTextures();`.
  - In `emitItems()`: for `HudItemKind::ExternalTexture`, look up `externalTextures[it.externalSlot]`; if non-zero, emit a mode-`2` quad with `flag = 0.f` (sRGB passthrough, no double-gamma), bottom-up V flip (`vTop = 1.f - it.v0`, `vBottom = 1.f - it.v1`), color `{1, 1, 1}`, alpha `1.f`, optional rounded-corner clip `it.radius`.
  - At the end of `flush()`, bind `GL_TEXTURE_2D` to `0` so external FBO textures are never left bound when the next frame writes into them.

### 3.6 `DebugDraw` & `Renderer` Debug-Geometry Pass (`SosCore` + `SosEngineLib`)
- **New headless header/source in `SosCore`:** `include/render/DebugDraw.hpp` + `src/render/DebugDraw.cpp`:
  ```cpp
  struct DebugVertex {
      float x, y, z;
      float r, g, b, a;
  };
  class DebugDraw {
    public:
      std::vector<DebugVertex> depthLines; // Depth-tested GL_LINES (grid, world bounds)
      std::vector<DebugVertex> xrayLines;  // No-depth GL_LINES (selection wireframe, gizmo guides)
      std::vector<DebugVertex> xrayTris;   // No-depth GL_TRIANGLES (thick gizmo shafts, cones, cubes, rings, planes)

      void clear();
      bool empty() const;
      void line(Vec3 a, Vec3 b, Vec3 color, float alpha = 1.f, bool xray = false);
      void wireBox(const WorldTransform &wt, Vec3 localMin, Vec3 localMax, Vec3 color,
                   float alpha = 1.f, bool xray = false);
      void quadRibbon(Vec3 a, Vec3 b, double halfWidth, Vec3 viewDir, Vec3 color, float alpha = 1.f);
      void cone(Vec3 baseCenter, Vec3 tip, double radius, int segments, Vec3 color, float alpha = 1.f);
      void solidCube(Vec3 center, Vec3 axisX, Vec3 axisY, Vec3 axisZ, double halfSize,
                     Vec3 color, float alpha = 1.f);
      void ringRibbon(Vec3 center, Vec3 axisU, Vec3 axisV, double radius, double halfWidth,
                      Vec3 viewDir, int segments, Vec3 color, float alpha = 1.f);
      void solidQuad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 color, float alpha = 1.f);
  };
  ```
- **GPU Pass & Projection Override in [include/render/Renderer.hpp](file:///d:/Work/Starta-Engine-Core/include/render/Renderer.hpp) & [src/render/Renderer.cpp](file:///d:/Work/Starta-Engine-Core/src/render/Renderer.cpp):**
  - Public members:
    - `const DebugDraw *debugDraw = nullptr;`
    - `const Projection *projectionOverride = nullptr;` — inside `renderView()`, select `const auto &lens = projectionOverride ? *projectionOverride : (entities ? entities->rig.projection : defaultProjection);` so Edit Mode renders 3D geometry and `DebugDraw` with the exact same `EditorCamera` projection used by `ViewportPicker`, `GizmoController`, and `PresentPass` SSAO (default `nullptr` preserves existing behavior for all games and PIE Mode).
  - Private GPU resources: `ShaderProgram debugProg; GLuint debugVao = 0, debugVbo = 0; std::size_t debugVboCapacity = 0;` (all freed in `~Renderer()`).
  - Shader binds `FrameBlock` at UBO binding 0 and uses exact same camera-basis projection as `scene`/`particleProg`, taking `uniform vec3 camPos;` (so `vec3 rel = aPos - camPos` stays jitter-free) and `uniform int outputLinear;` (when `linearOutput == true`, converts sRGB debug colors to linear `pow(c, 2.2)` so gizmo reds/greens/blues look vivid after tone-mapping).
  - Executed at the end of `renderPass()` right after Stage 6 (`drawParticlesAndTrails`), strictly guarded by `if (!skipPlanar && debugDraw && !debugDraw->empty())` so grids and gizmos **never** appear in reflection probes or planar water reflections.
  - Sub-order: (1) `depthLines` (`GL_DEPTH_TEST` on, `glDepthMask(GL_FALSE)`, `GL_BLEND` on, `GL_LINES`, line width `1.0f` for macOS Core Profile safety); (2) `xrayLines` (`GL_DEPTH_TEST` off, `GL_LINES`); (3) `xrayTris` (`GL_DEPTH_TEST` off, `GL_CULL_FACE` off, `GL_TRIANGLES`). Restores `glDepthMask(GL_TRUE)`, `glEnable(GL_DEPTH_TEST)`, `glDisable(GL_BLEND)`, `glEnable(GL_CULL_FACE)`, and unbinds VAO/VBO to 0.

### 3.7 Native SOS UI v2 Editor Widgets & Dock Layout (`SosCore`)
- **Extend `UiInput` ([include/game/UiContext.hpp](file:///d:/Work/Starta-Engine-Core/include/game/UiContext.hpp)):**
  Add default-initialized fields (zero breaking changes):
  ```cpp
  bool modShift = false;
  bool modCtrl = false;
  bool modAlt = false;
  bool mouseDoubleClick = false;
  ```
- **Add 5 Editor-Grade Widget Groups to `UiContext`:**
  1. **Menu Bar (`beginMenuBar`, `endMenuBar`, `beginMenu`, `endMenu`, `menuItem`):**
     - `beginMenuBar(float height = 28.f)` renders a full-width frameless bar at `(0, 0, windowWidth, height)`.
     - Clicking a `beginMenu(id, label)` opens a layer-110 popup directly below the header; while any menu is open, hovering an adjacent menu switches smoothly to it (standard desktop menu UX).
     - `menuItem(label, shortcut, enabled, checked)` shows right-aligned shortcut hint, closes the active menu on click, and returns `true`.
  2. **Tree Node (`treeNode`):**
     - `struct UiTreeNodeResult { bool open = false; bool clicked = false; bool rightClicked = false; bool doubleClicked = false; };`
     - `UiTreeNodeResult treeNode(std::string_view id, std::string_view label, int depth, bool hasChildren, bool &expanded, bool selected);`
     - Renders indent `depth * 14.f`, clickable chevron (`ChevronRight` / `ChevronDown`) when `hasChildren`, accent selection fill, hover highlight, and truncated label.
  3. **Numeric Drag & Vec3 Fields (`dragFloat`, `vec3Field`):**
     - `bool dragFloat(std::string_view id, std::string_view label, float &value, float speed = 0.05f, float minVal = -1e9f, float maxVal = 1e9f, const char *fmt = "%.3f");`
     - Interaction semantics:
       - Press + drag horizontally > `3 px`: continuously adjusts `value` by `dragDeltaX * speed * (modShift ? 0.1f : 1.0f)`.
       - Click without dragging (release within `3 px`): enters inline `textInput` edit mode for that widget ID, pre-populated with formatted value; pressing `Enter` or clicking outside parses `std::strtof` and commits; `Escape` cancels and restores pre-edit value.
     - `bool vec3Field(std::string_view id, std::string_view label, Vec3 &value, float speed = 0.05f, float resetValue = 0.f);`
       - Renders label + 3 compact equal-width `dragFloat` boxes with colored left-edge chips (`X` coral-red `{.88,.28,.26}`, `Y` emerald `{.26,.78,.42}`, `Z` azure `{.28,.56,.92}`). Right-clicking a chip resets that axis to `resetValue`.
     - **Undo Coalescing Hooks on `UiContext`:**
       - `bool lastItemEditStarted() const;` (true on the exact frame a drag/slider/text edit begins)
       - `bool lastItemEditFinished() const;` (true on the exact frame mouse is released from a drag/slider or Enter/blur commits a numeric/text edit)
       - Every Inspector edit captures its "before" state on `lastItemEditStarted()` and pushes **exactly one** `UndoStack` command on `lastItemEditFinished()`.
  4. **Color Picker (`colorPicker`):**
     - `bool colorPicker(std::string_view id, std::string_view label, Vec3 &rgb);`
     - Displays label + rounded color swatch button + hex preview; clicking opens a layer-110 popup containing live swatch preview, R / G / B `slider`s (`0..1`), and a hex `#RRGGBB` input. Emits `lastItemEditStarted()` on popup open / slider grab and `lastItemEditFinished()` on slider release or popup close.
  5. **Dock Layout (`include/game/UiDockLayout.hpp` + `src/game/UiDockLayout.cpp`):**
     ```cpp
     struct UiDockRects {
         UiRect menuBar;
         UiRect toolbar;
         UiRect left;
         UiRect center;
         UiRect right;
         UiRect bottom;
         UiRect statusBar;
     };
     struct UiDockState {
         float menuBarHeight = 28.f;
         float toolbarHeight = 38.f;
         float statusBarHeight = 24.f;
         float leftWidth = 270.f;
         float rightWidth = 330.f;
         float bottomHeight = 0.f; // Collapsed in M1; ready for M2 Assets/Console dock
         bool showLeft = true;
         bool showRight = true;
         bool showBottom = false;
     };
     class UiDockLayout {
       public:
         static UiDockRects update(UiContext &ui, UiDockState &state);
     };
     ```
     - Clamps `leftWidth` to `[180, windowWidth * 0.42]`, `rightWidth` to `[220, windowWidth * 0.42]`, and guarantees `center.w >= 240`, `center.h >= 160` even when shrinking the window.
     - Draws interactive `5 px` vertical splitters between `left`/`center` and `center`/`right` (and horizontal splitter above `bottom` when `showBottom`), highlighting on hover/drag and updating `state` live in the **same frame** before 3D viewport rendering.

---

## 4. Studio Architecture (`SosEditorLib` + `SosEditor`)

### 4.1 Same-Frame Zero-Lag Render Pipeline (`EditorApp`)
Each frame in `EditorApp::run()` executes in this exact order:
1. **Poll OS Window & Input (`EditorInput`):** Collects keyboard state, modifiers (`Shift`/`Ctrl`/`Alt`), double-click detection (`<= 320 ms` and `<= 5 px`), mouse position/buttons/wheel, text input, clipboard, and window drawable/logical size.
2. **Process Mode & Simulation:**
   - **Edit Mode:** Update `EditorCamera` (only if pointer is inside previous-frame `vpRect`, no modal/popup active, and no gizmo drag active) + process `GizmoController` drag/click + process editor keyboard shortcuts (suppressed whenever `ui.wantCaptureKeyboard()`). Advance `renderer->advanceTime(dt)` so sky/water stay alive.
   - **PIE Playing Mode:** Build viewport-local `GameInput` (translating mouse into `(mouseX - vpRect.x, mouseY - vpRect.y)` and `width/height` to `vpRect`, optionally engaging `RelativeMouse` capture when `scene.rig.mode == CameraMode::FirstPerson` and viewport has PIE focus; `Esc` releases PIE cursor capture). Step `scene.tick(dt, pieInput)`, `renderer->advanceTime(dt)`, and `scene.audio.sync(scene, dt)`.
   - **PIE Paused Mode:** Simulation paused (unless user clicked **Step**, which runs a single `1.0 / 60.0` tick). Inspector and Hierarchy stay fully interactive for live inspection.
3. **Pass 1 — Native SOS UI v2 Layout (`UiContext` + `HudCanvas`):**
   - `ui.beginFrame(canvas, uiIn)`
   - `dock = UiDockLayout::update(ui, dockState)` → computes **exact current-frame `vpRect = dock.center`** immediately after any splitter drag!
   - Emit `canvas.externalTexture(vpRect.x, vpRect.y, vpRect.w, vpRect.h, /*slot=*/1)` as the center viewport surface.
   - Draw Menu Bar, Toolbar, Hierarchy Panel, Viewport HUD Overlay (PIE border, active mode/tool chip), Inspector Panel, Status Bar, `UiToastQueue`, and any active modal (Unsaved Changes, Fallback Path Input).
   - `ui.endFrame()`
4. **Pass 2 — Offscreen Linear-HDR 3D Viewport Render:**
   - Compute `vpFrame` from `vpRect` × `contentScale` and `state.renderScale`.
   - Select active camera & projection:
     - Edit Mode: `editorCamera.camera()` + `editorCamera.projection()` (default 60° vertical FOV).
     - PIE Playing / Paused: `scene.rig.camera` + `scene.rig.projection`.
   - Populate `DebugDraw` (Edit Mode only):
     - World XZ ground grid (major lines every `5 m`, minor every `1 m`, centered around camera XZ snapped to `5 m`, subtle alpha fade near edges; X-axis red & Z-axis blue origin lines).
     - Selected entity wireframe AABB highlight (subtle accent) + active 3D Transform Gizmo (`Translate`/`Rotate`/`Scale`).
     - Light/Probe icon wire indicators (e.g. small diamond/sphere around `PointLightComponent` / `ReflectionProbeComponent`).
   - Resize `RenderTarget` to `vpFrame.scene` with selected MSAA; bind target; set `renderer->debugDraw = (mode == Edit ? &debugDraw : nullptr)` and `renderer->projectionOverride = (mode == Edit ? &editorCamera.projection() : nullptr)`; `renderer->render(cam, {}, vpFrame, 3, state.wireframe, &scene)`.
   - Resolve HDR target and run `GLuint vpTex = present.runToTexture(target, vpFrame, proj, scene.lighting.post, activeAa == Antialiasing::Fxaa)`.
5. **Pass 3 — Studio Compositing to Screen (FBO 0):**
   - `hud.bindExternalTexture(1, vpTex);`
   - Bind FBO `0`, `glViewport(0, 0, drawable.x, drawable.y)`, clear background (`{.04, .05, .06, 1.0}`), `hud.draw(canvas, hostFrame)`.
   - `window.display();`

> Result: Resizing any dock splitter updates `vpRect` in Pass 1 and renders the 3D scene at the exact new dimensions in Pass 2 of the **same frame** — zero stretching, zero 1-frame lag.

### 4.2 `EditorCamera` Navigation Contract
| Gesture (inside Viewport, Edit Mode) | Behavior |
|---|---|
| **RMB + Drag** | Free-look yaw/pitch around camera eye; updates `pivot = pos + forward * distance` |
| **RMB held + `W`/`A`/`S`/`D` / `E`/`Q`** | Fly-Cam forward/back/strafe/up/down (`8 m/s`, `Shift` = `24 m/s`, `Ctrl` = `2.5 m/s`) |
| **Alt + LMB + Drag** | Orbit camera around `pivot` (clamps pitch to `[-88°, +88°]`) |
| **MMB + Drag** | Pan `pivot` and camera along camera `right`/`up` plane (speed scales linearly with `distance`) |
| **Mouse Wheel** | Dolly zoom (`distance = clamp(distance * pow(0.88, scrollY), 0.4, 300.0)`) |
| **`F` Key** | Frame selected entity (computes entity world AABB radius; moves `pivot` to center and sets `distance = max(2.5, radius * 2.8)`) |

### 4.3 `ViewportPicker` Exact Algorithm (Headless `SosEditorLib`)
Given viewport-local ray `Ray r = screenToWorldRay(...)` and `vpFrame`:
1. **Mesh AABB Cache:** `std::unordered_map<const Mesh *, std::pair<Vec3, Vec3>> localAabbCache` (lazily computed per unique `Mesh*`, padding flat axes by `1e-4` so planes are always pickable).
2. **Candidate Evaluation:** Iterate all active entities in `scene.entities()`:
   - **Icon / Helper Entities** (`pointLight`, `reflectionProbe`, `audioSource`, `particles`, `trail`, or entity with no mesh/skinned/instanced):
     - Project `wt.position` via `worldToScreen(wt.position, vpFrame)`.
     - If `sp.visible` and screen distance `hypot(mouseLocalX - sp.x, mouseLocalY - sp.y) <= 15.f`, record as icon hit with depth `sp.depth`.
   - **`MeshComponent`** (when `visible && asset && !asset->empty()`):
     - Compute `Mat4 inv = wt.toMat4().inverseAffine()`.
     - Local ray: `origL = inv.transformPoint(r.origin)`, `dirL = inv.transformVector(r.direction)` (**do not normalize `dirL`** so parametric `t` equals exact world-space distance!).
     - Broadphase: slab test against cached local AABB (`t >= 0 && t < bestMeshT`).
     - Narrowphase: double-sided Möller–Trumbore across triangles of `*asset` (every 3 `Vertex` entries), updating `bestMeshT` and `bestMeshId`.
   - **`SkinnedMeshComponent`**: local AABB expanded `1.75×` around center → broadphase slab hit.
   - **`InstancedMeshComponent`**: test per-instance world AABB slab hit.
3. **Priority Resolution:**
   - If an icon hit exists AND (no mesh hit OR `iconDepth <= bestMeshT + 0.5`), select nearest icon hit (so lights embedded inside lamps/fixtures remain easy to pick!).
   - Otherwise select `bestMeshId` (or `0` if nothing hit).

### 4.4 `GizmoController` Exact Math (Headless `SosEditorLib`)
- **Scale Factor:** `s = std::clamp(length(entityWorldPos - camPos) * 0.16, 0.25, 25.0)`.
- **Basis Axes:**
  - `World` space: `{ {1,0,0}, {0,1,0}, {0,0,1} }`.
  - `Local` space: `{ unit(wt.col0), unit(wt.col1), unit(wt.col2) }` (fallback to world axes on degenerate zero scale).
- **Handle Visuals (all macOS-safe triangles/quad ribbons via `DebugDraw`):**
  - **Translate (`W`):** 3 colored shafts (`quadRibbon`) of length `1.0 * s` + solid `cone` tips (`0.22 * s` long, `0.07 * s` radius) + 3 translucent planar squares (`XY`, `XZ`, `YZ`, offset `0.25*s .. 0.48*s`).
  - **Rotate (`E`):** 3 colored `ringRibbon` circles of radius `0.95 * s` (`48` segments) around X, Y, Z axes.
  - **Scale (`R`):** 3 colored shafts of length `0.95 * s` + `solidCube` end caps (`0.08 * s`) + white center `solidCube` (`0.11 * s`) for uniform scaling.
  - Hovering or dragging a handle brightens it to warm yellow `{1.0, 0.92, 0.35}`.
- **Parent-Aware Local Transform Update:**
  - When translating an entity with `parentId() != 0`, compute `Mat4 invParent = scene.worldTransform(*parent).toMat4().inverseAffine()` and apply `localDelta = invParent.transformVector(worldDelta)` to `beforeTransform.position`.
  - When rotating: compute angle delta `dTheta` in the drag plane around the axis (snapping to `snapRotateDeg` when snap enabled). If `beforeTransform.orientation` is set (or for clean multi-axis local rotation), compose quaternion `Quat::fromAxisAngle(localAxis, dTheta)` and keep Euler `rotation` in sync when `orientation` is empty (single-axis delta directly added to `rotation.x / y / z` when in Local mode without orientation, or decomposed from basis when in World mode).
  - When scaling: compute signed axis projection delta `delta`, apply `scaleAxis = sign * max(0.01, |beforeScaleAxis| + delta)` (optional `snapScale` rounding).
- **Undo Integration:** `beginDrag()` snapshots `beforeTransform`; `endDrag()` returns `std::optional<TransformDelta>` so the caller pushes one `TransformCommand` onto `UndoStack`.

### 4.5 `UndoStack` & Command Set (Headless `SosEditorLib`)
- Maximum history depth: **128 commands** (evicts oldest on overflow).
- Tracks `savedCursor_` (`std::optional<std::size_t>`) — `isDirty()` is `cursor_ != savedCursor_` (so undoing all edits back to last save cleanly clears the `*` dirty indicator!).
- **M1 Command Types:**
  1. `TransformCommand`: `(entityId, beforeTransform, afterTransform)`.
  2. `EntitySnapshotCommand`: `(label, entityId, beforeEntityJson, afterEntityJson)` — restores all component fields of `entityId` in-place (preserving `id`, `parentId`, and `children`). Used for Inspector property edits, Material edits, Rename, Add/Remove Component.
  3. `CreateEntityCommand`: `(label, subtreeJson, rootId, parentId)` — `execute` spawns via `deserializeEntitySubtree(..., preserveIds=true)` (using the pre-allocated ID on redo); `undo` destroys `rootId` + `scene.flushDestroyed()`.
  4. `DeleteSubtreeCommand`: `(label, subtreeJson, rootId, parentId)` — `execute` destroys `rootId` + `scene.flushDestroyed()`; `undo` restores exact subtree via `deserializeEntitySubtree(..., preserveIds=true)`.
  5. `ReparentCommand`: `(entityId, oldParentId, oldLocalTransform, newParentId, newLocalTransform)` — reparents keeping world transform (`newLocal = inverse(newParentWorld) * oldWorld`) and cleanly reverses both parent link and local transform on undo.
  6. `SceneSettingsCommand`: `(label, beforeLighting, beforeRig, beforeCamTarget, afterLighting, afterRig, afterCamTarget)`.

### 4.6 `PieController` Lifecycle & Safety Guarantees
- **Start Play (`F5` or Toolbar Play):**
  - Captures `prePlaySnapshot_ = SceneSerializer::serialize(scene)` (includes `"nextEntityId"` and all entity IDs) + `prePlaySelectedId_ = state.selectedId`.
  - Sets `mode = EditorMode::Playing`, resets PIE focus flag (`viewportHasPieFocus = true`).
- **Pause (`F6` or Toolbar Pause):** Toggles `Playing <-> Paused`. Releases cursor capture on pause.
- **Step Frame (when Paused):** Calls `scene.tick(1.0 / 60.0, {})` once.
- **Stop (`F5` or Toolbar Stop):**
  - Calls `mixer->stopAll(0.015f, true)` (if audio device open).
  - Calls `SceneSerializer::deserialize(prePlaySnapshot_, scene, /*clearExisting=*/true, /*preserveIds=*/true)`.
  - Calls `scene.rig.resetFollowState()`.
  - Restores `state.selectedId = scene.find(prePlaySelectedId_) ? prePlaySelectedId_ : 0`.
  - Sets `mode = EditorMode::Edit`, clears `prePlaySnapshot_`.
- **In-PIE Edits Rule:** Inspector & Hierarchy remain live during Play/Pause so developers can inspect physics velocities or experiment with light/material tweaks, and **Stop** always cleanly reverts to the pre-Play snapshot without corrupting `UndoStack`. (File Save / Undo / Redo are disabled during PIE with a toast reminder to Stop first so runtime physics states are never accidentally saved over authored levels.)

### 4.7 Exact M1 Inspector & Component Boundary
- **M1 Material Editing Scope:** Procedural textures (`ProceduralTexture` dropdown + `proceduralRelief`) and all scalar/color/toggle PBR & transparency parameters (`baseColor`, `roughness`, `metallic`, `emission`, `emissiveColor`, `uvScale`, `normalStrength`, `triplanar`, `planarReflection`, `doubleSided`, `alphaMode`, `blendStyle`, `opacity`, `alphaCutoff`, plus built-in presets `Stone`/`DirtRoad`/`Grass`/`CliffRock`/`Metal`/`Water`/`Glass`/`Hologram`). Custom image texture assignment from disk (`customAlbedo`..`customEmissive`, `metallicRoughnessPacked`) is deferred to **M2** alongside asset provenance.
- **M1 Create / Add-Component / Inspector Component Set (all 100% lossless in `SceneSerializer`):**
  1. **Transform:** Position, Rotation (degrees UI ↔ radians), Scale, Reset.
  2. **Mesh & Material:** Primitive swap (`Cube`/`Sphere`/`Plane`/`Cylinder`), tint, emission, visible, castsShadow, doubleSided, `maxDrawDistance`, `shadowMaxDistance`, PBR Material controls above.
  3. **Point / Spot Light:** Mode toggle (`Point`/`Spot`), color, intensity, range, direction, inner/outer angle degrees.
  4. **Collider:** Shape (`Box`/`Sphere`/`Capsule`), half/radius/segment, isTrigger, layer/mask presets.
  5. **RigidBody:** Kinematic toggle (`inverseMass = 0`), mass, gravity, friction, restitution + live read-only velocity & grounded status.
  6. **Reflection Probe:** `radius`, `intensity`, read-only `64x64 Cubemap` badge, and `Rebake` button (`dirty = true`) — matching `ReflectionProbeComponent` (`{radius, intensity, dirty}`) without changing `SkyProbe` shader mip constants.
  7. **Particle Emitter (Core M1 controls):** Built-in preset buttons (`Fire`/`Smoke`/`Sparks`/`Rain`), enabled, emissionRate, maxParticles, colorStart, colorEnd *(full emitter/trail/audio authoring expands in M3)*.
  - `TrailComponent` and `AudioSourceComponent` creation & authoring panels are deferred to **M3** (existing `TrailComponent` data on loaded scenes remains preserved by `SceneSerializer`).
- **Reparenting UX in M1:** Performed via Hierarchy right-click context menu (`Create Child`, `Reparent to Root`, `Duplicate`, `Delete`) and the Inspector's `Parent` dropdown (`None (Root)` + all valid non-descendant entities), always preserving world transform via `ReparentCommand`. Unified `UiContext` drag-and-drop (shared by Assets Window drag-to-spawn and Hierarchy tree drag-reparent) is scheduled for **M2**.
- **Scene View (when `selectedId == 0`):**
  - `CameraRig`: mode (`FirstPerson`/`ThirdPerson`/`TopDown`), `cameraTarget` selector, `followOffset`, `overheadOffset`, `eyeHeight`, `pivotOffset`, `avoidCollisions`, `projection` (vertical FOV degrees ↔ `focal`, `nearPlane`, `farPlane`), plus `Align Scene Camera to Viewport`.
  - `SceneLighting`: `sunDirection`, `sunColor`, `sunIntensity`, `ambient`, `shadows`, `shadowResolution`, `post.exposure`, `post.toneMap`, `post.bloom`, `post.ambientOcclusion`.

### 4.8 Default Starter Scene (`EditorScene::buildDefault`)
Launching `SosEditor` without `--open` builds a crisp, immediately inspectable studio showcase scene:
- Daytime balanced `SceneLighting` (warm angled sun, subtle sky clouds `0.25`, neutral PBR tone mapping, subtle bloom + SSAO enabled).
- **Ground** (`Plane`, scale `{24, 1, 24}`, `MaterialAsset::stone()` + static Box collider `{12, 0.1, 12}` at `y = -0.1` so physics bodies land on it immediately when hitting Play!).
- **Hero Cube** (`Cube`, at `{0, 1.5, 0}`, `MaterialAsset::metal({.88, .55, .28}, 0.25f)`, Box collider + dynamic `RigidBodyComponent` so pressing **Play** immediately demonstrates live gravity, collision, bounce, and clean **Stop** restore!).
- **Accent Sphere** (`Sphere`, at `{2.6, 0.85, -1.2}`, `MaterialAsset::glass()` or glossy ceramic).
- **Warm Lamp** (`PointLightComponent` at `{-2.2, 2.4, 1.8}`, warm amber `{1.0, 0.78, 0.45}`, intensity `3.5`, range `12.0`).
- **Scene CameraRig** positioned at `{0, 4.5, 9.5}` looking at the origin (`ThirdPerson` / free view).

### 4.9 Keyboard Shortcuts Summary
*(Active in Edit Mode whenever `!ui.wantCaptureKeyboard()`; `Ctrl` also maps to `Cmd`/`system` on macOS)*

| Shortcut | Action |
|---|---|
| `Ctrl+N` / `Ctrl+O` | New Scene / Open Scene (prompts if dirty) |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save As |
| `Ctrl+Z` / `Ctrl+Y` (`Ctrl+Shift+Z`) | Undo / Redo |
| `Ctrl+D` / `Delete` | Duplicate / Delete selected entity subtree |
| `Q` / `W` / `E` / `R` | Select / Translate / Rotate / Scale gizmo |
| `X` / `G` | Toggle Local/World space / Toggle Grid Snap |
| `F` | Frame selected entity in Editor Camera |
| `F5` / `F6` | Play/Stop PIE / Pause/Resume PIE |
| `Esc` | Release PIE cursor capture (in PIE) or close popup/clear focus |

---

## 5. Verification Plan

1. **New Headless CTest Target — `SosEditorTests` (`tests/EditorTests.cpp`):**
   - `UiDockLayout`: verifies splitter dragging, min-width/min-height clamping on small windows, and exact `center` rect recalculation.
   - `UiContext` editor widgets: `treeNode` expand/select/right-click, `dragFloat` horizontal scrub + inline text entry commit + `lastItemEditFinished` coalescing, `vec3Field`, `colorPicker`, `beginMenuBar`/`beginMenu`/`menuItem`.
   - `Scene` & `SceneSerializer` M1 upgrades: `spawnWithId` collision rejection & watermark update, `flushDestroyed()` immediate cleanup outside `tick()`, 64-bit `ParticleEmitterComponent::seed` lossless round-trip, `clearExisting=false` preserving scene lighting/rig, `serializeEntitySubtree` / `deserializeEntitySubtree` round-trip, UTF-8 path `saveFile`/`loadFile`.
   - `UndoStack`: Transform, EntitySnapshot, CreateEntity, DeleteSubtree (verifying **exact entity ID & child link preservation** after Delete → Undo → earlier Transform Undo!), Reparent (verifying world position preserved across rotated/scaled parent!), `isDirty()` clearing when undoing back to save point, 128-entry cap.
   - `ViewportPicker`: collider-less non-uniformly scaled mesh hit, negative-scale mesh hit, flat plane hit, occluded vs nearer mesh distance accuracy, PointLight icon priority over enclosing mesh, sky miss returns `0`.
   - `GizmoController`: Translate axis & plane drag (root + child under rotated parent), Rotate ring angle drag + degree snapping, Scale axis & uniform center drag + min-scale clamp.
   - `PieController`: Play → physics ticks move dynamic body + entity destroyed → Stop restores exact pre-Play positions, entity count, exact entity IDs, `nextEntityId`, and selection.
   - `EditorPanels`: headless smoke render of full Studio UI (MenuBar, Toolbar, Hierarchy, Inspector on Mesh/Light/Collider/RigidBody/ReflectionProbe/ParticleEmitter/Empty/Scene views, StatusBar) verifying zero crashes and expected `HudCanvas` commands (`ExternalTexture` slot 1 emitted at `dock.center`).
2. **GPU Lifetime & Pixel Checks — `SosGpuTests` (`tests/GpuLifetimeTests.cpp`):**
   - Verify `PresentPass::runToTexture` outputs `alpha == 255` on black/dark sky pixels with **both** `fxaa = false` and `fxaa = true`.
   - Verify `HudOverlay::bindExternalTexture` composites the offscreen viewport cleanly without deleting or leaking the texture handle.
   - Verify `Renderer::projectionOverride` overrides `Scene::rig.projection` accurately when set and falls back to `Scene::rig.projection` when `nullptr`.
   - Verify `Renderer::debugDraw` draws depth lines, X-ray lines, and gizmo triangles without leaking into reflection probes (`!skipPlanar`) and frees `debugVao`/`debugVbo` in `~Renderer()`.
   - Confirm **`0` live GL objects** across all tracked VAOs, VBOs, shaders, programs, FBOs, textures, renderbuffers, and queries after teardown.
3. **End-to-End Studio Smoke Test:**
   - Run `SosEditor.exe --smoke-test`: launches full Studio window, renders 60 frames covering Edit Mode with gizmos + splitter resize + PIE Play/Pause/Step/Stop transitions, asserts `GL_NO_ERROR`, and exits cleanly with code `0`.
   - Run full existing CTest suite (`ctest --output-on-failure -C Release`) confirming all 5 existing suites + new `SosEditor` suite pass 100%.
