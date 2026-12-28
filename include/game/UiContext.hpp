#pragma once
#include "assets/FontAsset.hpp"
#include "game/HudCanvas.hpp"
#include "input/InputCode.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sos {

struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const {
        return px >= x && py >= y && px <= x + w && py <= y + h;
    }
};

enum class UiAnchor : std::uint8_t {
    TopLeft = 0,
    TopCenter,
    TopRight,
    CenterLeft,
    Center,
    CenterRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
    Stretch
};

enum class UiPanelMode : std::uint8_t {
    Interactive = 0,  // Draws chrome and captures pointer hits over its bounds
    Passive,          // Draws chrome without blocking world clicks behind it
    FramelessPassive  // Invisible layout container with no background chrome or hit capture
};

struct UiItemState {
    UiRect rect{};
    bool hovered = false;
    bool held = false;
    bool pressed = false;
    bool released = false;
    bool clicked = false;
    bool rightClicked = false;
    bool focused = false;
    bool dragging = false;
    float dragDeltaX = 0.f;
    float dragDeltaY = 0.f;
};

struct UiInput {
    float mouseX = 0, mouseY = 0;
    bool mouseDown = false;
    bool mousePressed = false;
    bool mouseReleased = false;
    float scrollY = 0.f;
    bool navUp = false, navDown = false, navLeft = false, navRight = false, navAccept = false;
    float windowWidth = 1180.f, windowHeight = 740.f;

    // UI v2 extensions:
    float dt = 1.f / 60.f;
    bool mouseRightDown = false;
    bool mouseRightPressed = false;
    bool mouseRightReleased = false;
    std::string textEntered;
    bool keyBackspace = false;
    bool keyDelete = false;
    bool keyEnter = false;
    bool keyEscape = false;
    bool keyTab = false;
    bool keyHome = false;
    bool keyEnd = false;
    bool keyCopy = false;
    bool keyPaste = false;
    bool keySelectAll = false;
    std::string clipboardText;
    std::function<void(std::string_view)> onSetClipboard;

    // Editor / desktop modifiers:
    bool modShift = false;
    bool modCtrl = false;
    bool modAlt = false;
    bool mouseDoubleClick = false;
};

struct UiTreeNodeResult {
    UiRect rect{};
    bool open = false;
    bool clicked = false;
    bool rightClicked = false;
    bool doubleClicked = false;
};

struct UiDragPayload {
    std::string type;  // e.g. "asset:model", "asset:texture", "asset:material", "asset:prefab", "asset:audio", "hierarchy:entity"
    std::string data;  // Project-relative path or entity ID string
    std::string label; // Short caption drawn on floating ghost pill
};

enum class UiSoundEvent : std::uint8_t { Hover = 0, Click, Toggle, Slider };

struct UiTheme {
    Vec3 panelBg{.065, .080, .095};
    float panelAlpha = .88f;
    Vec3 headerBg{.10, .125, .145};
    Vec3 border{.78, .86, .92};
    float borderAlpha = .20f;
    Vec3 controlBg{.13, .16, .19};
    Vec3 controlHover{.19, .235, .28};
    Vec3 controlActive{.26, .31, .36};
    Vec3 accent{.96, .68, .30};
    Vec3 accentDark{.62, .42, .16};
    Vec3 text{.95, .96, .93};
    Vec3 muted{.64, .70, .74};
    Vec3 danger{.90, .26, .24};
    Vec3 success{.22, .86, .62};
    float padding = 14.f;
    float spacing = 8.f;
    float rowHeight = 28.f;
    float cornerRadius = 6.f;
    float textScale = 1.35f; // Scale factor for built-in 5x8 font (when font == nullptr)
    float fontScale = 1.0f;  // Scale multiplier for TrueType FontAsset (1.0 = native pixelSize)
    FontAssetPtr font;       // Optional TrueType font; nullptr uses crisp built-in 5x8 font

    static UiTheme darkGlass();
    static UiTheme light();
    static UiTheme minimal();
    static UiTheme highContrast();
};

/// Lightweight immediate-mode UI context built on HudCanvas (pure SosCore, headless-testable).
class UiContext {
    using UiId = std::uint64_t;

    enum class LayoutKind : std::uint8_t { Panel, VStack, HStack, Grid, ScrollArea };

    struct ContainerFrame {
        LayoutKind kind = LayoutKind::Panel;
        UiRect bounds{};
        UiRect clipBounds{};
        float cursorX = 0.f, cursorY = 0.f;
        float startX = 0.f, startY = 0.f;
        float viewHeight = 0.f;
        float contentWidth = 0.f;
        float gap = 8.f;
        float rowHeight = 28.f;
        float appliedScroll = 0.f;
        float *scrollOffset = nullptr;
        int gridCols = 1;
        int gridIndex = 0;
        float gridCellW = 0.f;
        float gridCellH = 0.f;
        float maxRowItemH = 0.f;
        float maxItemW = 0.f;
        float pad = 0.f;
        bool shrinkWidth = false;
        bool clipped = false;
        bool pushedLayer = false;
        bool isModal = false;
        bool isPopup = false;
        bool *popupOpenPtr = nullptr;
        bool drawScrollTrack = false;
        bool active = true;
    };

    struct RowFrame {
        float startX = 0, y = 0, height = 0, gap = 8.f;
        std::vector<float> colWidths;
        int currentCol = 0;
    };

    HudCanvas *canvas_ = nullptr;
    UiInput in_{};
    UiTheme theme_{};
    std::vector<UiTheme> themeStack_;

    UiId hotId_ = 0;
    UiId prevHotId_ = 0;
    UiId activeId_ = 0;
    UiId rightActiveId_ = 0;
    UiId lastWidgetId_ = 0;
    bool lastWidgetHovered_ = false;
    bool widgetConsumedScroll_ = false;
    int focusedIndex_ = -1;
    int widgetCounter_ = 0;
    bool wantMouse_ = false;
    bool wantKeyboard_ = false;
    bool wantsEscape_ = false;
    bool hostBlocked_ = false;

    bool modalActiveThisFrame_ = false;
    bool modalActivePrevFrame_ = false;
    bool popupActiveThisFrame_ = false;
    int activeModalDepth_ = 0;
    int activePopupDepth_ = 0;

    float prevMouseX_ = 0.f, prevMouseY_ = 0.f;
    bool hasPrevMouse_ = false;

    // Text input & dropdown state across frames:
    UiId focusedTextId_ = 0;
    std::size_t caretPos_ = 0;
    bool textSelectAll_ = false;
    bool lastTextCommitted_ = false;
    float caretBlink_ = 0.f;

    UiId openDropdownId_ = 0;
    UiRect openDropdownRect_{};

    // Editor widget state across frames:
    bool lastEditStarted_ = false;
    bool lastEditFinished_ = false;
    UiId dragFloatEditId_ = 0;
    std::string dragFloatBuf_;
    float dragFloatOrig_ = 0.f;
    float dragAccumDist_ = 0.f;
    UiId openColorPickerId_ = 0;
    Vec3 colorPickerOrig_{};
    UiId openMenuId_ = 0;
    bool inMenuBar_ = false;
    bool menuOpenedThisFrame_ = false;
    float menuBarX_ = 0.f, menuBarY_ = 0.f, menuBarH_ = 28.f;
    UiRect activeMenuPopupRect_{};
    float activeMenuItemY_ = 0.f;

    // Unified Drag-and-Drop state across frames:
    UiRect lastItemRect_{};
    UiId dragCandidateId_ = 0;
    float dragOriginX_ = 0.f, dragOriginY_ = 0.f;
    UiDragPayload dragCandidatePayload_{};
    bool dragActive_ = false;
    bool dragConsumedThisFrame_ = false;
    UiDragPayload activeDragPayload_{};

    std::vector<UiId> idStack_;
    std::vector<ContainerFrame> containers_;
    std::vector<RowFrame> rows_;
    std::vector<UiRect> currentHitRects_;
    std::vector<UiRect> prevHitRects_;
    std::vector<UiRect> currentOverlayBlockRects_;
    std::vector<UiRect> prevOverlayBlockRects_;
    std::string pendingTooltip_;
    float tooltipX_ = 0, tooltipY_ = 0;

    float elapsedTime_ = 0.f;
    bool focusedTextSeenThisFrame_ = false;
    bool dragFloatEditSeenThisFrame_ = false;
    UiId lastTreeClickId_ = 0;
    float lastTreeClickTime_ = -10.f;
    float lastTreeClickX_ = 0.f, lastTreeClickY_ = 0.f;
    UiId doubleClickPendingId_ = 0;
    bool popupActivePrevFrame_ = false;

    UiId makeId(std::string_view label) const;
    float activeTextScale(float bitmapScale = 0.f) const;
    float fitScale(std::string_view text, float preferredScale, float maxWidth,
                   float minBitmapScale = 0.9f) const;
    float effectiveRowHeight(float minHeight = 0.f) const;
    bool inHStack() const;
    UiRect nextRect(float height, float explicitWidth = 0.f, float intrinsicWidth = 0.f);
    void advanceCursor(float height);
    bool pointerAllowed(const UiRect &r) const;
    bool isFocusedWidget(int idx) const { return focusedIndex_ >= 0 && focusedIndex_ == idx; }
    void emitSound(UiSoundEvent ev);
    void closeContainer(LayoutKind expected);

  public:
    std::function<void(UiSoundEvent)> onSound;

    void beginFrame(HudCanvas &canvas, const UiInput &input);
    void endFrame();

    bool wantsMouseAt(float x, float y) const;
    bool wantCaptureMouse() const { return wantMouse_; }
    bool wantCaptureKeyboard() const { return wantKeyboard_; }
    /// True when Escape should blur a focused textInput or dismiss an open modal/popup/dropdown.
    bool wantsEscape() const { return wantsEscape_; }
    bool hasActiveModal() const { return modalActiveThisFrame_ || modalActivePrevFrame_; }
    bool isTextInputCommitted() const { return lastTextCommitted_; }
    bool lastItemEditStarted() const { return lastEditStarted_; }
    bool lastItemEditFinished() const { return lastEditFinished_; }
    UiRect lastItemRect() const { return lastItemRect_; }
    void setKeyboardCaptured(bool captured) { wantKeyboard_ = captured; }

    // Unified Drag-and-Drop (shared by Assets Window, Inspector slots, Viewport, and Hierarchy):
    void beginDragSource(std::string_view id, const UiRect &itemRect, UiDragPayload payload);
    bool hasActiveDrag(std::string_view acceptedType = {}) const;
    const UiDragPayload *activeDragPayload() const {
        return dragActive_ ? &activeDragPayload_ : nullptr;
    }
    std::optional<UiDragPayload> acceptDragDrop(const UiRect &targetRect,
                                                std::string_view acceptedType,
                                                bool drawHighlight = true);
    /// Used by GameHost while host-level SettingsMenu is open so scene UI stays passive underneath.
    void setHostBlocked(bool blocked) { hostBlocked_ = blocked; }
    void registerHitRect(UiRect r);

    HudCanvas &canvas() { return *canvas_; }
    const UiInput &input() const { return in_; }
    UiTheme &theme() { return theme_; }
    const UiTheme &theme() const { return theme_; }

    // Scoped styling & theme stack:
    void pushTheme(const UiTheme &theme);
    void popTheme();
    void pushFont(FontAssetPtr font, float fontScale = 1.f);
    void pushAccent(Vec3 accent);
    void pushPanelAlpha(float alpha);
    void pushCornerRadius(float radius);

    void pushId(std::string_view id);
    void pushId(int id);
    void popId();

    // Responsive screen anchoring (positive offsetX/offsetY move inward from outer edges):
    UiRect anchoredRect(UiAnchor anchor, float w, float h, float offsetX = 0.f,
                        float offsetY = 0.f) const;

    // Panels & nested layout containers:
    bool beginPanel(std::string_view id, float x, float y, float w, float h,
                    std::string title = {}, float bottomReserved = 0.f,
                    float *scrollOffset = nullptr, UiPanelMode mode = UiPanelMode::Interactive);
    bool beginAnchoredPanel(std::string_view id, UiAnchor anchor, float w, float h,
                            float offsetX = 0.f, float offsetY = 0.f, std::string title = {},
                            UiPanelMode mode = UiPanelMode::Interactive,
                            float bottomReserved = 0.f, float *scrollOffset = nullptr);
    void endPanel();

    bool beginVStack(std::string_view id, float gap = -1.f, float padding = 0.f);
    void endVStack();
    bool beginHStack(std::string_view id, float height = 0.f, float gap = -1.f,
                     float padding = 0.f);
    void endHStack();
    bool beginGrid(std::string_view id, int columns, float cellHeight, float gap = -1.f);
    void endGrid();
    bool beginScrollArea(std::string_view id, float width, float height, float &scrollOffset);
    void endScrollArea();

    // Deferred overlay containers (drawn above clipped panels on layers 100 / 110):
    bool beginModal(std::string_view id, float w, float h, std::string title = {},
                    bool *open = nullptr, bool dimBackdrop = true);
    void endModal();
    bool beginPopup(std::string_view id, UiRect bounds, bool *open = nullptr);
    void endPopup();

    void beginRow(int columns, float height = 0.f);
    void beginSplitRow(float leftFraction, float height = 0.f, float gap = 20.f);
    void endRow();
    void spacing(float px = 6.f);
    void separator();
    void sectionHeader(std::string_view title);
    void label(std::string_view text, float scale = 1.4f, bool muted = false);
    void wrappedText(std::string_view text, float scale = 1.3f, bool muted = false);
    void valueRow(std::string_view key, std::string_view value, Vec3 valueColor = {.95, .96, .93});
    void badge(std::string_view text, Vec3 bgColor, Vec3 textColor = {.06, .07, .08});

    // Custom widget autonomy escape hatch:
    UiRect allocateRect(float width, float height);
    UiItemState interact(std::string_view id, UiRect r, bool focusable = true);

    // Core interactive widgets:
    bool button(std::string_view label, float width = 0.f, bool highlighted = false);
    bool buttonAt(std::string_view id, UiRect r, std::string_view label, bool highlighted = false);

    bool toggle(std::string_view label, bool &value);
    bool toggleAt(std::string_view id, UiRect r, std::string_view label, bool &value);

    bool checkbox(std::string_view label, bool &value);
    bool radioButton(std::string_view label, int &current, int optionValue);

    bool slider(std::string_view label, float &value, float minVal, float maxVal,
                const char *fmt = "%.2f", float step = 0.f);
    bool sliderAt(std::string_view id, UiRect r, std::string_view label, float &value, float minVal,
                  float maxVal, const char *fmt = "%.2f", float step = 0.f);

    bool cycle(std::string_view label, int &index, std::span<const std::string_view> options);
    bool cycleAt(std::string_view id, UiRect r, std::string_view label, int &index,
                 std::span<const std::string_view> options);

    bool dropdown(std::string_view id, std::string_view label, int &index,
                  std::span<const std::string_view> options);

    bool tabs(std::string_view id, int &activeTab, std::span<const std::string_view> labels);

    bool textInput(std::string_view id, std::string_view label, std::string &value,
                   std::size_t maxLen = 64, std::string_view placeholder = {});

    void image(TextureImagePtr texture, float w, float h, float radius = 0.f,
               Vec3 tint = {1, 1, 1}, float alpha = 1.f);
    bool imageButton(std::string_view id, TextureImagePtr texture, float w, float h,
                     std::string_view caption = {}, bool selected = false, float radius = 6.f);

    void progressBar(std::string_view label, float fraction01, Vec3 fillColor = {.22, .86, .62},
                     std::string_view overlayText = {});
    void radialGauge(std::string_view id, float radius, float fraction01,
                     Vec3 fillColor = {.22, .86, .62}, std::string_view centerText = {});

    bool collapsingHeader(std::string_view id, std::string_view label, bool &open);

    // Editor / Studio widgets (100% native SOS UI v2):
    bool beginMenuBar(float height = 28.f);
    void endMenuBar();
    bool beginMenu(std::string_view id, std::string_view label);
    void endMenu();
    bool menuItem(std::string_view label, std::string_view shortcut = {}, bool enabled = true,
                  bool checked = false);

    UiTreeNodeResult treeNode(std::string_view id, std::string_view label, int depth,
                              bool hasChildren, bool &expanded, bool selected);

    bool dragFloat(std::string_view id, std::string_view label, float &value, float speed = 0.05f,
                   float minVal = -1e9f, float maxVal = 1e9f, const char *fmt = "%.3f");
    bool dragFloatAt(std::string_view id, UiRect r, float &value, float speed = 0.05f,
                     float minVal = -1e9f, float maxVal = 1e9f, const char *fmt = "%.3f",
                     Vec3 chipColor = {}, bool hasChip = false, std::string_view chipText = {});
    bool vec3Field(std::string_view id, std::string_view label, Vec3 &value, float speed = 0.05f,
                   float resetValue = 0.f);
    bool colorPicker(std::string_view id, std::string_view label, Vec3 &rgb);

    bool keyBindButton(std::string_view id, std::string_view label, const InputBinding &binding,
                       bool listening);

    void tooltip(std::string_view text);
};

/// Lightweight expiring toast notification queue rendered on layer 150.
class UiToastQueue {
    struct Toast {
        std::string message;
        Vec3 accent{.96, .68, .30};
        float remaining = 3.f;
        float duration = 3.f;
    };
    std::vector<Toast> toasts_;

  public:
    void push(std::string message, float durationSec = 3.f, Vec3 accent = {.96, .68, .30});
    void update(float dt);
    void draw(UiContext &ui, UiAnchor anchor = UiAnchor::TopRight, float offsetX = 16.f,
              float offsetY = 16.f);
    std::size_t size() const { return toasts_.size(); }
    void clear() { toasts_.clear(); }
};

} // namespace sos
