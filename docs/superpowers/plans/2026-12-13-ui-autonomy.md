# Starta Engine Core — UI v2 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Upgrade `Starta-Engine-Core`'s UI system with player-facing visual/layout/widget autonomy (TrueType fonts, images, 9-slice, SDF circles/arcs/gradients/shadows, Z-layers, anchors, stacks/grids/scrollAreas, modals/popups/toasts, `interact()`, `textInput`, `dropdown`, `worldToScreen`, `showHostBar`) plus an optional data-driven JSON `UiDocument` + `UiBindings` layer, keeping 100% backward compatibility with M4 tests and `SettingsMenu`.

**Architecture:** Clean `StartaCore` (headless: `FontAsset`, `FontLoader`, `HudCanvas`, `UiContext`, `UiDocument`, `CameraRig::worldToScreen`) vs. `StartaEngineLib` (OpenGL/SFML: `HudOverlay`, `GameWindowInput`, `GameHost`). `UiDocument` renders directly through `UiContext` so immediate-mode and JSON layouts share one theme, focus, clip, and GPU batching pipeline.

**Tech Stack:** C++20, CMake 3.24+, OpenGL 3.3 Core, SFML 2.6, privately vendored `third_party/stb/stb_truetype.h`.

**Spec:** `D:\Work\Starta-Engine-Core\docs\superpowers\specs\2026-12-13-ui-autonomy-design.md`

## Global Constraints
- `stb_truetype.h` stays privately vendored in `third_party/stb/` — never included by any public header in `include/`.
- 100% backward compatibility with `HudCanvas::measureTextWidth("Hello", 2.f) == 58.f`, `measureTextHeight(2.f) == 14.f`, `HudCanvas::items` (layer 0), `SettingsMenu`, `SceneTests`, and `GpuLifetimeTests` (0 live GL objects on shutdown).
- `HudOverlay` uploads sRGB UI textures as `GL_RGBA8` passthrough (no double-gamma darkening) and auto-flips UVs via `TextureImage::topDown`.
- `SettingsMenu` draws on host layer `300`; `Escape` priority: cancel rebind -> close `SettingsMenu` -> dismiss scene `textInput`/modal/popup/dropdown -> open `SettingsMenu`.
- Clean build under MSVC `/W4 /permissive- /Zc:__cplusplus /utf-8` and Clang/GCC `-Wall -Wextra`.

## Review Focus
- **Texture gamma & vertical flip:** Both `AssetCache::texture` (`topDown == false`) and top-down procedural `TextureImage` (`topDown == true`) render right-side-up and un-darkened in `HudOverlay`; verified in `GpuLifetimeTests`.
- **Escape & keyboard capture arbitration:** Typing in `textInput` suppresses `R`/`1-9`/`F3`/`F4`/`WASD`; `Escape` blurs `textInput` or closes a scene modal without opening `SettingsMenu`; verified in `SceneTests`.
- **TTF scaling & 0-clip layout:** `FontAsset` at `20px+` expands row/header/tooltip heights dynamically without clipping; verified in `SceneTests` & `GpuLifetimeTests`.
- **Passive HUD & FPS capture:** `UiPanelMode::Passive` and `FramelessPassive` (`UiAnchor::Stretch`) do not register background hit rects and do not break world clicks or FPS mouse capture; verified in `SceneTests`.
- **JSON security & round-trip:** Traversal (`..`), absolute paths, and NUL bytes hard-fail `UiDocument::parse`/`loadFile`; safe relative paths with empty `baseDir` round-trip cleanly; `reloadIfModified` preserves last-good doc on syntax error; verified in `SceneTests`.

---

### Task 1: Vendor `stb_truetype.h` & Implement `FontAsset`/`FontLoader`, `TextureImage::topDown`, `CameraRig::worldToScreen`
- **Files:** Create `third_party/stb/stb_truetype.h`, `include/assets/FontAsset.hpp`, `src/assets/FontLoader.cpp`; modify `include/render/MaterialAsset.hpp`, `src/assets/TextureLoader.cpp`, `include/assets/AssetCache.hpp`, `include/render/CameraRig.hpp`, `src/render/CameraRig.cpp`, `CMakeLists.txt`.

### Task 2: Upgrade `HudCanvas` & `HudOverlay` (Images, 9-Slice, TTF, SDF Circles/Arcs/Gradients/Shadows, Z-Layers)
- **Files:** Modify `include/game/HudCanvas.hpp`, `src/game/HudCanvas.cpp`, `include/render/HudOverlay.hpp`, `src/render/HudOverlay.cpp`.

### Task 3: Upgrade `UiContext`, `GameWindowInput`, `GraphicsSettings`, and `GameHost`
- **Files:** Modify `include/game/UiContext.hpp`, `src/game/UiContext.cpp`, `include/input/GameWindowInput.hpp`, `src/input/GameWindowInput.cpp`, `include/render/GraphicsSettings.hpp`, `src/game/GameHost.cpp`.

### Task 4: Implement Optional Data-Driven JSON Layer (`UiDocument` & `UiBindings`)
- **Files:** Create `include/game/UiDocument.hpp`, `src/game/UiDocument.cpp`; modify `CMakeLists.txt`.

### Task 5: Comprehensive Tests, Documentation & Full Verification
- **Files:** Modify `tests/SceneTests.cpp`, `tests/GpuLifetimeTests.cpp`, `README.md`.
- **Verification:** Rebuild Release + `StartaGpuTests`, run all 5 headless CTest suites (`StartaDeterminism`, `StartaSimulation`, `StartaScenes`, `StartaAudio`, `StartaEngineLink`) and `StartaGpuTests.exe` (including 0 live GL objects check).
