# Starta Engine Core — Player-Facing UI v2 (Hybrid Immediate-Mode + JSON) Design Specification

**Date:** 2026-12-13  
**Repository:** `D:\Work\Starta-Engine-Core`  
**Scope:** Player-facing game UI autonomy on a shared core ready for future editor tools, using a **Hybrid authoring model** (supercharged C++ immediate-mode `UiContext` + optional data-driven JSON `UiDocument`).

---

## 1. Intent & Why

Starta Engine Core's v0.3 M4 UI system provides a solid baseline (`HudOverlay` SDF rounded rects, 5×8 ASCII bitmap font, scissor clipping, `UiContext` panels/rows with 7 basic controls, and the built-in `SettingsMenu`), but five bottlenecks prevent developers from building full, polished, custom game UIs:
1. No image/sprite/9-slice rendering, no TrueType (`.ttf`) fonts, and no circles, radial arcs, gradients, or drop shadows in `HudOverlay`.
2. Fixed pixel positioning only (`beginPanel(x, y, w, h)`), no responsive screen anchors, no nested stack/grid/scroll containers, no scoped style overrides, and no deferred overlay/modal/popup Z-layer (clipping prevents dropdowns and modals).
3. `GameHost` unconditionally draws the bottom scene-selector bar over every app, and `GameWindowInput` does not forward `TextEntered`, right-click, clipboard, or `dt` to `UiInput`.
4. Only 7 interactive widgets exist, with no low-level `interact()` escape hatch for building custom game widgets (minimaps, radial skill wheels, drag-and-drop inventory slots) and no `CameraRig::worldToScreen` helper for 3D floating markers.
5. No declarative/data-driven UI option for authoring and tweaking menus or HUD layouts via JSON without recompiling C++.

**UI v2** removes all five ceilings while keeping 100% backward compatibility with existing v0.3 M4 scenes, `SettingsMenu`, `SceneTests`, and `GpuLifetimeTests` (including 0 leaked GL objects on shutdown).

---

## 2. Goals, Non-Goals & Anti-Goals

### Goals
- **Full Visual Autonomy (`HudCanvas` + `HudOverlay` + `FontLoader`):**
  - Custom TrueType (`.ttf`/`.otf`) font loading & glyph-atlas baking in `StartaCore` (privately vendoring `third_party/stb/stb_truetype.h`, never exposed in public headers), preserving the built-in 5×8 bitmap font as zero-config fallback.
  - Textured images, UV sub-rects, rounded image masking, and pixel-crisp 9-slice panels reusing `TextureImagePtr` / `TextureLoader`.
  - Analytical SDF circles/rings, radial arcs (cooldowns, circular health bars), linear gradients, and soft drop shadows in `HudOverlay`'s unified OpenGL 3.3 Core shader.
  - Z-ordered draw layers on `HudCanvas` so popups, dropdowns, modals, and tooltips always render above clipped panels without breaking `canvas.items` layer-0 compatibility.
- **Responsive Layout, Scoped Styling & Custom Widgets (`UiContext`):**
  - Responsive `UiAnchor` (`TopLeft`..`BottomRight`, `Stretch`) and `beginAnchoredPanel`.
  - Nested containers: `beginVStack`/`endVStack`, `beginHStack`/`endHStack`, `beginGrid`/`endGrid`, `beginScrollArea`/`endScrollArea`.
  - Scoped theme/style overrides (`pushTheme`/`popTheme`, `pushFont`, `pushStyleColor`, `pushCornerRadius`, `pushAlpha`) + built-in theme presets (`darkGlass`, `light`, `minimal`, `highContrast`).
  - Deferred `beginModal` (dimmed click-blocking backdrop), `beginPopup`, and `toast` notifications.
  - Low-level custom-widget primitive: `UiItemState ui.interact(id, rect, focusable)` + `ui.allocateRect(w, h)` so developers can invent any custom interactive element with automatic hit-testing, clipping, drag delta, focus, tooltips, and click-capture safety.
  - Complete widget suite: `textInput` (keyboard text entry, caret, backspace/delete, Enter/Esc, Ctrl+C/V/A), `dropdown`, `checkbox`, `radioButton`, `image`, `imageButton`, `progressBar`, `radialGauge`, `collapsingHeader`, `badge`, `wrappedText`.
- **Host & 3D Integration:**
  - `GraphicsSettings::showHostBar` (default `true` for compatibility; set `false` for full-screen game UI autonomy).
  - `GameWindowInput` forwards `sf::Event::TextEntered`, editing/nav keys, right mouse button, clipboard, and `dt` to `UiInput`; suppresses gameplay hotkeys while `ui.wantCaptureKeyboard()` is true.
  - `CameraRig::worldToScreen(...)` for 3D floating health bars, nameplates, and quest markers.
- **Hybrid Data-Driven JSON Layer (`UiDocument` + `UiBindings`):**
  - Zero-dependency `.ui.json` loader/serializer in `StartaCore` that renders directly through `UiContext` (single renderer, single focus/clipping/style pipeline).
  - Clean C++ `UiBindings` for callbacks (`onClick`), live data getters/pointers (`bindText`, `bindFloat`, `bindBool`, `bindInt`, `bindString`, `bindVisible`), and `bindCustom(id, fn)` slots so immediate-mode custom C++ widgets embed seamlessly inside JSON layouts.
  - Optional `reloadIfModified()` for rapid live UI iteration.

### Non-Goals
- No editor-specific chrome yet (docking window manager, multi-pane splitters, undo/redo command stack, property-reflection inspector, file-system browser) — those belong to a future Editor Tools phase built on top of this shared core.
- No rich-text/HTML/CSS engine, complex Unicode bidirectional text shaping (RTL/HarfBuzz), or multi-line code editor widget (UI v2 targets crisp printable ASCII `0x20..0x7E` in both 5×8 and `.ttf` fonts).
- No third-party runtime dependencies beyond single-header public-domain `third_party/stb/stb_truetype.h`.

### Anti-Goals (Failure Conditions)
- Breaking any existing M4 `HudCanvas`, `UiContext`, `SettingsMenu`, `SceneTests`, or `GpuLifetimeTests` assertion.
- Exposing `stb_truetype.h` in any public header under `include/`.
- Leaking OpenGL texture IDs from UI image or font caches on `HudOverlay` destruction (`glIsTexture` must report 0 live engine textures after shutdown).
- Typing inside a `textInput` triggering gameplay hotkeys (`R` reload, `1–9` scene switch, `WASD`, `F3`/`F4`).
- Allowing malformed `.ui.json` or `.ttf` files to crash, hang, or escape `AssetPaths::resolveWithin` sandboxing.

---

## 3. Constraints

- **Headless / GPU Split:** `FontAsset`, `FontLoader`, `HudCanvas`, `UiContext`, `UiDocument`, `UiBindings`, and `CameraRig::worldToScreen` live strictly inside **`StartaCore`** (zero OpenGL or SFML dependency; 100% unit-testable in headless CI across Windows MSVC, macOS ARM64, and Linux GCC). Only `HudOverlay`, `GameWindowInput`, and `GameHost` live in **`StartaEngineLib`**.
- **Compiler Hygiene:** Clean under MSVC `/W4 /permissive- /Zc:__cplusplus /utf-8`, Clang/GCC `-Wall -Wextra`, and ASan + UBSan.
- **Security & Bounds (Phase 1 Hardening parity):**
  - `FontLoader`: cap file size at `32 MiB`, `pixelSize` in `[8.f, 128.f]`, atlas dimensions `<= 2048×2048`.
  - `UiDocument`: cap JSON file size at `8 MiB`, node count at `8,192`, nesting depth at `64`, reject invalid/traversal asset paths via `AssetPaths::resolveWithin`.
- **Backward Compatibility:**
  - `HudCanvas::measureTextWidth("Hello", 2.f) == 58.f` and `HudCanvas::measureTextHeight(2.f) == 14.f` remain exact when `font == nullptr`.
  - `HudCanvas::items` remains the layer-0 item vector; deferred overlay layers (`layer > 0`) store in `HudCanvas::overlayLayers` (`std::map<int, std::vector<Item>>`) and flush in ascending layer order after layer `0`.

---

## 4. Approaches Considered

1. **Pure Immediate-Mode C++ (`UiContext` only):** Fastest and simplest, zero schema maintenance, but every UI layout tweak requires editing C++ and recompiling.
2. **Hybrid — Supercharged Immediate-Mode Core + Optional JSON `UiDocument` *(Selected)*:** Build all rendering, layout, styling, overlay, and widget autonomy into `HudCanvas`/`HudOverlay`/`UiContext`, and layer an optional zero-dependency JSON `UiDocument` + `UiBindings` directly on top of `UiContext`. Developers can write 100% C++ immediate-mode UI, 100% JSON-driven UI, or mix both (e.g., JSON HUD + custom C++ minimap slot) using one unified pipeline.
3. **Full Retained Widget Tree (Godot `Control` / CSS-Flexbox):** Persistent OOP node graph with dirty-tree diffing and event bubbling. Too heavy for Starta's lean static-library philosophy and duplicates state management already owned by `Scene`. Rejected.

---

## 5. System Architecture & Detailed Design

### 5.1 Typography: `FontAsset` & `FontLoader` (`StartaCore`)
- **Files:** `third_party/stb/stb_truetype.h`, `include/assets/FontAsset.hpp`, `src/assets/FontLoader.cpp`, plus `AssetCache::font(...)` in `include/assets/AssetCache.hpp`.
- **Data Model (`FontAsset`):**
  ```cpp
  struct GlyphMetrics {
      float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // Normalized atlas UVs
      float xOff = 0, yOff = 0;             // Offset from cursor baseline in logical px
      float width = 0, height = 0;          // Quad size in logical px
      float advance = 0;                    // Horizontal cursor advance in logical px
      bool valid = false;
  };
  struct FontAsset {
      std::uint64_t cacheId = 0;            // Monotonic unique ID for GPU atlas caching
      float pixelSize = 20.f;               // Logical design pixel height
      float ascent = 16.f, descent = -4.f, lineHeight = 22.f;
      unsigned atlasWidth = 0, atlasHeight = 0;
      std::vector<std::uint8_t> atlasAlpha; // R8 row-major bitmap (atlasWidth * atlasHeight)
      std::array<GlyphMetrics, 95> glyphs{}; // Printable ASCII 0x20..0x7E
      bool valid() const;
      float measureWidth(std::string_view text, float scale = 1.f) const;
      float measureHeight(float scale = 1.f) const;
  };
  using FontAssetPtr = std::shared_ptr<const FontAsset>;
  ```
- **Baking Strategy:** `FontLoader::load` / `loadMemory` validates the `.ttf`/`.otf` buffer, scales via `stbtt_ScaleForPixelHeight`, packs ASCII `0x20..0x7E` with 1 px padding into an `R8` atlas (auto-sizing 256→512→1024→2048 up to fit cleanly), and records exact glyph metrics. Baking at `2×` internal resolution (or storing `oversample = 2` while reporting logical metrics) keeps text razor-sharp on Retina/HiDPI displays.
- **Word Wrapping (`HudCanvas::wrapText`):** Splits on spaces and `\n`, breaks single words longer than `maxWidth`, works identically for both built-in 5×8 font (`font == nullptr`) and any `FontAssetPtr`.

### 5.2 Expanded `HudCanvas` & `HudOverlay` (`StartaCore` + `StartaEngineLib`)
- **`HudItemKind` additions:**
  - Existing: `Rect`, `RoundedRect`, `Text`, `Icon`, `Line`, `PushClip`, `PopClip`
  - New: `Image`, `Circle`, `RadialArc`, `GradientRect`, `ShadowRect`
- **`HudCanvas::Item` additions:**
  - `TextureImagePtr texture;` (for `Image` / `nineSlice`)
  - `FontAssetPtr font;` (optional TrueType font for `Text`; `nullptr` uses built-in 5×8)
  - `float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;` (sub-rect UVs for sprite sheets & 9-slice, or `startAngle`/`sweepAngle`/`innerRadius`/`blur` parameters)
  - `Vec3 color2{1, 1, 1}; float alpha2 = 1.f; bool horizontal = false;` (for `GradientRect`)
- **Z-Layers on `HudCanvas`:**
  - `void pushLayer(int zOrder);` / `void popLayer();` (layer stack defaults to `0`).
  - Items emitted while active layer `== 0` append directly to `HudCanvas::items` (100% compatible with existing callers/tests).
  - Items emitted while active layer `!= 0` append to `HudCanvas::overlayLayers[zOrder]`.
  - Each layer maintains its own clip stack inside `HudOverlay::draw(...)` so layer `0` panel scissors never clip layer `100` popups/dropdowns/modals or layer `200` tooltips.
- **Shader Modes & Color/Orientation Contract (`src/render/HudOverlay.cpp`):**
  - Keep vertex format compact and extend `vParams` mode encoding:
    - Mode 0 (`mode == 0`): Built-in 5×8 bitmap font (`GL_R8`, `GL_NEAREST`, crisp threshold)
    - Mode 1 (`mode == 1`): TrueType `FontAsset` (`GL_R8`, `GL_LINEAR`, smooth `alpha = vFill.a * tex.r`)
    - Mode 2 (`mode == 2`): Textured `Image` / 9-slice (`GL_RGBA8`, `GL_LINEAR`, tint `vFill * tex`, optional SDF rounded-corner clip when `radius > 0`). Because `PresentPass` already writes display-space sRGB to framebuffer `0` with `GL_FRAMEBUFFER_SRGB` disabled, sRGB `TextureImage`s (`srgb == true`) upload as `GL_RGBA8` passthrough (avoiding double-gamma darkening), while linear `TextureImage`s (`srgb == false`) apply display sRGB encoding in the shader.
    - Mode 3 (`mode == 3`): Analytical SDF `RoundedRect` / `Circle` / `GradientRect` (supports per-vertex fill color interpolation for smooth gradients + bordered SDF edge!)
    - Mode 4 (`mode == 4`): Analytical SDF `ShadowRect` (soft Gaussian-like falloff over `blur` radius using `smoothstep(-blur, blur, d)`)
    - Mode 5 (`mode == 5`): Analytical SDF `RadialArc` (exact ring distance `abs(r - midR) - halfThick` intersected with signed angular sweep `[startAngle, startAngle + sweep]`, smooth anti-aliased edges)
  - **Row Orientation (`topDown`):** Add `bool topDown = false;` to `TextureImage` (`MaterialAsset.hpp`). `TextureLoader` sets `topDown = !flipY` (so `loadAlbedo(..., flipY = true)` / `AssetCache::texture` has `topDown = false` for OpenGL bottom-up rows, while `loadAlbedoMemory(..., flipY = false)` and top-down procedural buffers set `topDown = true`). `HudOverlay` flips `v0`/`v1` automatically when `!tex->topDown`, allowing 2D UI and 3D PBR materials to share `AssetCache::texture` seamlessly with right-side-up rendering and accurate 9-slice top/bottom borders.
  - **Texture Cache Lifecycle:**
    - `std::unordered_map<const TextureImage *, CachedTex>` (guarded with `std::weak_ptr<const TextureImage>` + monotonic ID or `shared_ptr` key cleanup on each `draw()` frame for expired `weak_ptr`s) and `std::unordered_map<std::uint64_t, CachedFontTex>` (with `std::weak_ptr<const FontAsset>`).
    - `~HudOverlay()` iterates both caches and calls `glDeleteTextures` on every handle, guaranteeing **0 live GL textures** on shutdown.
  - **9-Slice Helper (`HudCanvas::nineSlice`):** Pure `StartaCore` helper emitting up to 9 `Image` items (4 unstretched corners, 4 edge strips, 1 center fill) using pixel border widths converted to texture UVs; gracefully clamps borders if `w < left + right` or `h < top + bottom`.

### 5.3 Input, Clipboard, Host Chrome & `CameraRig::worldToScreen`
- **`UiInput` additions (`include/game/UiContext.hpp`):**
  - `float dt = 1.f / 60.f;`
  - `bool mouseRightDown = false, mouseRightPressed = false, mouseRightReleased = false;`
  - `std::string textEntered;` (filtered printable ASCII `0x20..0x7E` collected from `sf::Event::TextEntered`)
  - `bool keyBackspace = false, keyDelete = false, keyEnter = false, keyEscape = false, keyTab = false, keyHome = false, keyEnd = false;`
  - `bool keyCopy = false, keyPaste = false, keySelectAll = false;`
  - `std::string clipboardText;` (read on paste) + `std::function<void(std::string_view)> onSetClipboard;`
- **`GameWindowInput` & `GameHost` Arbitration (`src/input/GameWindowInput.cpp`, `src/game/GameHost.cpp`):**
  - `WindowFrame` adds `textEntered`, editing/clipboard flags, and explicit `bool escapePressed = false;` separated from `F1` (`toggleMenu`).
  - **Escape & Keyboard Priority Order (Design Call):**
    1. If `settingsMenu.isListening()` → cancel key rebind (existing behavior).
    2. Else if `settingsMenu.open` → close `SettingsMenu`.
    3. Else if `ui.wantsEscape()` (a scene `textInput` is focused, OR a scene `modal`/`popup`/`dropdown` is open) → deliver `keyEscape = true` to `UiInput` to blur/dismiss the scene UI and do **not** open `SettingsMenu` on that press (`F1` still opens `SettingsMenu` anytime unless rebinding).
    4. Else → toggle `SettingsMenu` (existing behavior).
  - **Keyboard Capture:** Focused `textInput` and open scene `modal` both set `ui.wantCaptureKeyboard() = true`. When `uiCapturesKeyboard` is true, `GameWindowInput` suppresses gameplay movement/actions plus `R` reload, `1–9` scene selection, `F3`, and `F4`, while still forwarding `TextEntered`, arrows, Backspace, Delete, Enter, Escape, Home, End, and Ctrl+C/V/A.
  - **Host Layering Over Scene UI:** `GameHost` wraps `settingsMenu.draw(...)` in `canvas.pushLayer(300)` / `popLayer()` (above scene modals `100`, popups `110`, toasts `150`, tooltips `200`) and passes `ui.setHostBlocked(settingsMenu.open)` while drawing `s.drawUi(ui)` so scene UI stays visible underneath but cannot steal clicks or override `SettingsMenu`. `SettingsMenu::draw(...)` itself continues emitting on the active layer (layer `0` in standalone `SceneTests`).
  - **First-Person Mouse Capture Hygiene:** Once First-Person mouse capture is active (`captured == true`), sweeping the hidden cursor over a passive HUD panel does **not** release capture; capture only releases when `settingsMenu.open`, a scene modal/popup/textInput opens, or the user presses `Esc`/`F1`.
  - **Host Chrome Control:** `GameHost` respects `GraphicsSettings::showHostBar` (default `true`; when `false`, skips drawing the bottom `1 Title  R Restart  F1/Esc Settings` strip).
  - **Clipboard:** `GameHost` binds `sf::Clipboard::getString()` / `sf::Clipboard::setString(...)` into `UiInput` (safe no-op in headless tests).
- **`CameraRig::worldToScreen` (`include/render/CameraRig.hpp`, `src/render/CameraRig.cpp`):**
  - Reuses existing `Projection::project(camera, worldPos, aspect)` so 2D screen coordinates stay bit-exact with `screenToWorldRay` and `Renderer`.
  - Returns `ScreenPoint { float x = 0, y = 0, depth = 0; bool inFront = false; bool visible = false; }`:
    - `inFront == true` whenever `projection.project(...)` succeeds (`depth > 1e-9`), populating window-space `(x, y)` even when outside viewport edges so off-screen compass/quest indicators can clamp them.
    - `visible == true` strictly when `inFront && x >= 0.f && x <= width && y >= 0.f && y <= height` (so floating health bars/nameplates guard simply with `if (pt.visible)`).

### 5.4 Supercharged Immediate-Mode `UiContext` (`include/game/UiContext.hpp`, `src/game/UiContext.cpp`)
- **Theme Presets, Font Scale Semantics & Scoped Styles (Design Call):**
  - `UiTheme` gains `FontAssetPtr font;` (default `nullptr`), `Vec3 danger{.90, .26, .24};`, `Vec3 success{.22, .86, .62};`, `float textScale = 1.35f;` (used when `font == nullptr`, preserving 7 px × 1.35 = 9.45 px for `SettingsMenu` & M4 tests), and `float fontScale = 1.0f;` (multiplier applied when `font != nullptr`, where `1.0f` renders at the font's native baked `pixelSize`).
  - When `theme_.font != nullptr`, `UiContext` dynamically computes widget row height (`std::max(theme_.rowHeight, font->lineHeight * theme_.fontScale + 12.f)`), panel header height, tooltip height, and `fitTextScale` from `font->measureWidth`/`measureHeight`, and passes `theme_.font` into `HudCanvas::panel` titles — preventing clipping/overflow at any baked font size.
  - Static factories: `UiTheme::darkGlass()` (current default), `UiTheme::light()`, `UiTheme::minimal()`, `UiTheme::highContrast()`.
  - Scoped stack: `pushTheme(const UiTheme &)` / `popTheme()`, plus convenience mutators `pushFont(FontAssetPtr)`, `pushAccent(Vec3)`, `pushPanelAlpha(float)`, `pushCornerRadius(float)` (each pushes a modified copy onto `themeStack_`, popped cleanly by `popTheme()` or RAII `UiScope`).
- **Responsive Anchoring & Passive HUD Panels (Design Call):**
  - `enum class UiAnchor : std::uint8_t { TopLeft, TopCenter, TopRight, CenterLeft, Center, CenterRight, BottomLeft, BottomCenter, BottomRight, Stretch };`
  - `enum class UiPanelMode : std::uint8_t { Interactive = 0, Passive, FramelessPassive };`
    - `Interactive` (default on existing `beginPanel` for backward compatibility): draws frosted chrome and registers `bounds` as a hit rect blocking world clicks behind it.
    - `Passive`: draws frosted chrome but does **not** register `bounds` as a hit rect (only interactive child widgets capture mouse) — ideal for HUD cards so world clicking and FPS look aren't blocked.
    - `FramelessPassive`: invisible layout container with no background chrome and no background hit capture — ideal for full-screen `UiAnchor::Stretch` HUD layout roots.
  - **Exact Anchor Offset Contract (no double-margin):**
    - `UiRect anchoredRect(UiAnchor anchor, float w, float h, float offsetX = 0.f, float offsetY = 0.f) const;` (no extra hidden `margin` parameter).
    - On `Left`/`Top` edges, positive `offsetX`/`offsetY` moves inward (`+X` / `+Y`). On `Right`/`Bottom` edges, positive `offsetX`/`offsetY` moves **inward** from the edge (`x = windowW - w - offsetX`, `y = windowH - h - offsetY`). On `Center` axes, positive moves `+X`/`+Y` from center.
    - On `UiAnchor::Stretch`: `offsetX` insets both left and right (`x = offsetX`, `width = w > 0 ? w : max(0, windowW - 2*offsetX)`), and `offsetY` insets both top and bottom (`y = offsetY`, `height = h > 0 ? h : max(0, windowH - 2*offsetY)`).
  - `bool beginAnchoredPanel(std::string_view id, UiAnchor anchor, float w, float h, float offsetX = 0.f, float offsetY = 0.f, std::string title = {}, UiPanelMode mode = UiPanelMode::Interactive, float bottomReserved = 0.f, float *scrollOffset = nullptr);`
- **Composable Layout Containers (Design Call on `HStack` Intrinsic Sizing):**
  - `beginVStack(id, float gap = -1.f, float padding = 0.f)` / `endVStack()`: vertical sub-group inside a panel or row column.
  - `beginHStack(id, float height = 0.f, float gap = -1.f, float padding = 0.f)` / `endHStack()`: horizontal left-to-right flow. Inside an `HStack`, widgets with omitted/zero explicit width auto-size to their **intrinsic content width** (`measureTextWidth + padding` for buttons/labels/badges/checkboxes/radios; sensible default width `160 px` for stretchable controls like `slider`/`progressBar`/`textInput`/`dropdown`), while explicit `width > 0` uses the requested width. Use `beginRow(columns)` (or JSON `"hstack"` with `"equalWidth": true` / `"type": "row"`) when equal column splitting is desired.
  - `beginGrid(id, int columns, float cellHeight, float gap = -1.f)` / `endGrid()`: wraps items automatically across `columns` equal-width cells and advances vertical cursor row-by-row on `endGrid()`.
  - `beginScrollArea(id, float width, float height, float &scrollOffset)` / `endScrollArea()`: clipped scrollable sub-region with wheel scrolling & scrollbar thumb, usable inside any panel/stack.
- **Deferred Overlays (Modals, Popups, Toasts):**
  - `beginModal(id, float w, float h, std::string title, bool *open = nullptr, bool dimBackdrop = true)` / `endModal()`: pushes `HudCanvas` layer `100`, draws full-screen dimmed backdrop (`registerHitRect` covering whole window so background widgets cannot be clicked!), centers panel, closes `*open = false` on `in_.keyEscape`.
  - `beginPopup(id, UiRect bounds, bool *open = nullptr)` / `endPopup()`: pushes `HudCanvas` layer `110`, clamps bounds inside window, closes `*open = false` on outside click or `Escape`.
  - Tooltips move to `HudCanvas` layer `200` in `endFrame()` so tooltips are NEVER clipped by parent panels!
  - `UiToastQueue` (`include/game/UiToast.hpp` or inside `UiContext.hpp`): simple `push(message, durationSec, accentColor)` + `draw(UiContext&, UiAnchor)` drawing stacked fading notification pills on layer `150`.
- **Custom Widget Autonomy Primitive:**
  - `UiRect allocateRect(float width, float height);` (respects active row, HStack, Grid, VStack, or Panel cursor).
  - `UiItemState interact(std::string_view id, UiRect r, bool focusable = true);`
    - Registers hit rect, enforces active clip rect, handles `hotId_`, `activeId_`, drag start/delta (`dragOriginX_`, `dragOriginY_`), right-click detection, focus navigation, and `lastWidgetHovered_` (so calling `ui.tooltip(...)` right after a custom widget works automatically!).
    - Modal blocking: when a modal is active on layer `100`, non-modal widgets on layer `0` automatically treat pointer input as blocked (`pointerAllowed` checks `modalActivePrevFrame_`).
- **New Standard Widgets:**
  - `bool textInput(std::string_view id, std::string_view label, std::string &value, std::size_t maxLen = 64, std::string_view placeholder = {});` — tracks `focusedTextId_`, caret index, blink timer (`dt`), printable char insert, Backspace/Delete, Left/Right/Home/End, Enter commit (returns `true` on edit or commit — returns `bool` modified, with `isTextInputCommitted()` helper), Esc blur, Ctrl+C/V/A, sets `wantKeyboard_ = true` while focused.
  - `bool dropdown(std::string_view id, std::string_view label, int &index, std::span<const std::string_view> options);` — tracks `openDropdownId_`, draws header button inline and opens a layer-`110` popup list below/above (auto-flips upward if near bottom of window!).
  - `bool checkbox(std::string_view label, bool &value);`
  - `bool radioButton(std::string_view label, int &current, int optionValue);`
  - `void image(TextureImagePtr tex, float w, float h, float radius = 0.f, Vec3 tint = {1, 1, 1}, float alpha = 1.f);`
  - `bool imageButton(std::string_view id, TextureImagePtr tex, float w, float h, std::string_view caption = {}, bool selected = false, float radius = 6.f);`
  - `void progressBar(std::string_view label, float fraction01, Vec3 fillColor = {.22, .86, .62}, std::string_view overlayText = {});`
  - `void radialGauge(std::string_view id, float radius, float fraction01, Vec3 fillColor = {.22, .86, .62}, std::string_view centerText = {});`
  - `bool collapsingHeader(std::string_view id, std::string_view label, bool &open);`
  - `void badge(std::string_view text, Vec3 bgColor, Vec3 textColor = {.06, .07, .08});`
  - `void wrappedText(std::string_view text, float scale = 1.3f, bool muted = false);`

### 5.5 Data-Driven JSON Layer: `UiDocument` & `UiBindings` (`StartaCore`)
- **Files:** `include/game/UiDocument.hpp`, `src/game/UiDocument.cpp`
- **Design Principle:** `UiDocument` parses a declarative `.ui.json` tree into lightweight `UiNode` structs and executes it by driving `UiContext` each frame — zero separate rendering backend, 100% parity with immediate-mode widgets and themes.
- **Supported Node Types:**
  - Containers: `"panel"`, `"modal"`, `"vstack"`, `"hstack"`, `"grid"`, `"scrollArea"`
  - Leaf Widgets: `"label"`, `"wrappedText"`, `"valueRow"`, `"badge"`, `"separator"`, `"spacing"`, `"button"`, `"image"`, `"imageButton"`, `"toggle"`, `"checkbox"`, `"slider"`, `"cycle"`, `"dropdown"`, `"tabs"`, `"textInput"`, `"progressBar"`, `"radialGauge"`, `"collapsingHeader"`, `"custom"`
- **JSON Schema Example:**
  ```json
  {
    "version": 1,
    "theme": "darkGlass",
    "fonts": { "heading": { "path": "fonts/inter.ttf", "size": 24 } },
    "textures": { "sword": "icons/sword.png" },
    "nodes": [
      {
        "type": "panel",
        "id": "hud_top",
        "anchor": "topLeft",
        "w": 320, "h": 140,
        "offsetX": 16, "offsetY": 16,
        "title": "PLAYER",
        "children": [
          { "type": "progressBar", "id": "hp_bar", "label": "HP", "bindFloat": "hp", "color": [0.90, 0.28, 0.25] },
          { "type": "hstack", "id": "actions", "height": 32, "gap": 8, "children": [
            { "type": "button", "id": "bag_btn", "label": "INVENTORY", "highlighted": true },
            { "type": "button", "id": "map_btn", "label": "MAP" }
          ]},
          { "type": "custom", "id": "minimap_slot", "w": 288, "h": 120 }
        ]
      }
    ]
  }
  ```
- **Asset Resolution & Security Contract (Design Call):**
  - Every asset path declared in `"fonts"` or `"textures"` is syntax-checked during `UiDocument::parse`: any unsafe path containing `..` traversal segments, absolute roots (`/` or drive letters `C:`), or NUL bytes **hard-fails** `parse`/`loadFile` (`ok == false`) with a clear security error.
  - For syntactically safe relative paths: when `baseDir` is non-empty, paths resolve via `AssetPaths::resolveWithin(baseDir, relPath)` using `AssetCache`; if `baseDir` is empty (in-memory `parse(doc.serialize())` round-trips) or the file is simply absent on disk, the document still succeeds (`ok == true`) and degrades gracefully to the fallback font / placeholder rect.
- **C++ Binding Surface (`UiBindings`):**
  - `onClick(id, std::function<void()>)` (for `button`, `imageButton`)
  - `bindVisible(id, std::function<bool()>)`
  - `bindText(id, std::function<std::string()>)` (dynamic labels, values, badge text, overlay text)
  - `bindFloat(id, float *ptr)` & `bindFloat(id, std::function<float()>, std::function<void(float)> = {})` (for `slider`, `progressBar`, `radialGauge`)
  - `bindBool(id, bool *ptr)` & `bindBool(id, std::function<bool()>, std::function<void(bool)> = {})` (for `toggle`, `checkbox`, `collapsingHeader`, `modal` open state)
  - `bindInt(id, int *ptr)` & `bindInt(id, std::function<int()>, std::function<void(int)> = {})` (for `cycle`, `dropdown`, `tabs`)
  - `bindString(id, std::string *ptr)` (for `textInput`)
  - `bindCustom(id, std::function<void(UiContext &, UiRect)>)` (for `"custom"` nodes — lets any C++ custom widget live cleanly inside a JSON layout!)
- **Persistence & Live Dev Reload:**
  - `UiDocument::parse(std::string_view json, const std::filesystem::path &baseDir = {})` → `UiDocumentLoadResult { ok, doc, error }`
  - `UiDocument::loadFile(const std::filesystem::path &path, AssetCache *cache = nullptr)`
  - `UiDocument::serialize() const` → formatted JSON string (round-trip tested)
  - `bool UiDocument::reloadIfModified(AssetCache *cache = nullptr)` — checks `std::filesystem::last_write_time`, reloads atomically (keeping the previous valid document active if a mid-edit JSON syntax error occurs!).

### 5.6 Verification Plan
1. **Headless `StartaScenes` CTest Suite:**
   - `FontLoader`: valid embedded minimal TTF test font baking, metric/width measurement, `wrapText`, invalid/oversized/corrupt font rejection without crash.
   - `HudCanvas`: `image`, `nineSlice` (normal + clamped small sizes), `circle`, `radialArc`, `gradientRect`, `shadowRect`, Z-layer separation (`items` layer 0 untouched + `overlayLayers` ordering).
   - `CameraRig::worldToScreen`: front-of-camera projection matches inverse of `screenToWorldRay`, behind-camera returns `visible == false`.
   - `UiContext`: all 10 `UiAnchor` placements across resizes, nested `VStack`/`HStack`/`Grid`/`ScrollArea`, `pushTheme`/`popTheme` scoping, `beginModal` click-blocking behind backdrop, `dropdown` popup selection & flip, `textInput` typing/backspace/caret/Enter/Esc/clipboard/`wantCaptureKeyboard`, `checkbox`/`radioButton`/`imageButton`/`progressBar`/`radialGauge`/`collapsingHeader`, and custom widget built with `allocateRect` + `interact` (drag delta + right-click + tooltip).
   - `UiDocument`: JSON parse/serialize round-trip, all node types + bindings (`onClick`, `bindFloat`, `bindBool`, `bindInt`, `bindString`, `bindVisible`, `bindCustom`), corrupt JSON & path-traversal rejection, `reloadIfModified` keeping last-good document on syntax error.
   - All existing `SettingsMenu` & M4 tests pass unmodified.
2. **Native GPU `StartaGpuTests`:**
   - Framebuffer readback tests for: textured `image` & `nineSlice` quads, TrueType `FontAsset` antialiased rendering, SDF `circle` & `radialArc` sweep, `gradientRect` & `shadowRect`, modal/dropdown rendering above a clipped layer-0 panel, and **0 live OpenGL textures/VAOs/VBOs/programs after shutdown** (`glIs*` driver audit).
3. **Full Matrix:** All 5 headless CTest suites (`StartaDeterminism`, `StartaSimulation`, `StartaScenes`, `StartaAudio`, `StartaEngineLink`) + `StartaGpuTests` pass on Windows x64 MSVC Release `/W4`.

---

## 6. Left to the Builder

- Exact SDF drop-shadow falloff curve and radial-arc anti-aliasing epsilon tuned for crispness at 1× and 2× DPI.
- Exact visual proportions/padding of new widgets (`checkbox`, `radioButton`, `dropdown` item height, `collapsingHeader` chevron placement, `UiToastQueue` slide animation curve) provided they pass 0-overlap / 0-clip layout checks.
- Exact internal struct organization of the private JSON parser inside `UiDocument.cpp` (following `SceneSerializer.cpp` / `GltfLoader.cpp` conventions).
- Generating or embedding a tiny valid permissive-licensed test `.ttf` byte array inside `SceneTests.cpp` / `GpuLifetimeTests.cpp` so tests run 100% offline on every OS without depending on system font directories.
