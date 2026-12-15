#pragma once
#include "assets/AssetCache.hpp"
#include "assets/FontAsset.hpp"
#include "game/UiContext.hpp"
#include "render/MaterialAsset.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sos {

enum class UiNodeType : std::uint8_t {
    Panel = 0,
    Modal,
    VStack,
    HStack,
    Row,
    Grid,
    ScrollArea,
    Label,
    WrappedText,
    ValueRow,
    Badge,
    Separator,
    Spacing,
    Button,
    Image,
    ImageButton,
    Toggle,
    Checkbox,
    Slider,
    Cycle,
    Dropdown,
    Tabs,
    TextInput,
    ProgressBar,
    RadialGauge,
    CollapsingHeader,
    Custom
};

struct UiFontDecl {
    std::string path;
    float size = 20.f;
};

struct UiNode {
    UiNodeType type = UiNodeType::Panel;
    std::string id;
    std::string title;
    std::string label;
    std::string text;
    std::string placeholder;
    std::string tooltip;

    // Layout & anchoring:
    std::optional<UiAnchor> anchor;
    UiPanelMode panelMode = UiPanelMode::Interactive;
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    float offsetX = 0.f, offsetY = 0.f;
    float gap = -1.f, padding = 0.f;
    int columns = 2;
    bool equalWidth = false;
    bool dimBackdrop = true;
    bool scrollable = false;

    // Visual & style overrides:
    std::string fontRef;
    std::string textureRef;
    std::optional<Vec3> color;
    std::optional<Vec3> textColor;
    std::optional<Vec3> accent;
    std::optional<float> panelAlpha;
    std::optional<float> cornerRadius;
    float radius = 0.f;
    float scale = 0.f;
    bool muted = false;
    bool highlighted = false;
    bool visible = true;

    // Control defaults & ranges:
    float floatValue = 0.f;
    float minValue = 0.f, maxValue = 1.f, step = 0.f;
    std::string format;
    bool boolValue = false;
    int intValue = 0;
    std::size_t maxLength = 64;
    std::vector<std::string> options;

    // Explicit binding keys (fall back to `id` when empty):
    std::string bindVisible;
    std::string bindText;
    std::string bindFloat;
    std::string bindBool;
    std::string bindInt;
    std::string bindString;

    std::vector<UiNode> children;
};

/// C++ callback & live-data binding table passed to `UiDocument::draw(ui, bindings)`.
class UiBindings {
  public:
    struct FloatBinding {
        std::function<float()> get;
        std::function<void(float)> set;
    };
    struct BoolBinding {
        std::function<bool()> get;
        std::function<void(bool)> set;
    };
    struct IntBinding {
        std::function<int()> get;
        std::function<void(int)> set;
    };
    struct StringBinding {
        std::function<std::string()> get;
        std::function<void(const std::string &)> set;
    };

    void onClick(std::string id, std::function<void()> cb) {
        clicks_[std::move(id)] = std::move(cb);
    }
    void bindVisible(std::string key, std::function<bool()> fn) {
        visible_[std::move(key)] = std::move(fn);
    }
    void bindText(std::string key, std::function<std::string()> fn) {
        texts_[std::move(key)] = std::move(fn);
    }
    void bindFloat(std::string key, float *ptr) {
        if (!ptr)
            return;
        floats_[std::move(key)] = {[ptr] { return *ptr; }, [ptr](float v) { *ptr = v; }};
    }
    void bindFloat(std::string key, std::function<float()> get,
                   std::function<void(float)> set = {}) {
        floats_[std::move(key)] = {std::move(get), std::move(set)};
    }
    void bindBool(std::string key, bool *ptr) {
        if (!ptr)
            return;
        bools_[std::move(key)] = {[ptr] { return *ptr; }, [ptr](bool v) { *ptr = v; }};
    }
    void bindBool(std::string key, std::function<bool()> get, std::function<void(bool)> set = {}) {
        bools_[std::move(key)] = {std::move(get), std::move(set)};
    }
    void bindInt(std::string key, int *ptr) {
        if (!ptr)
            return;
        ints_[std::move(key)] = {[ptr] { return *ptr; }, [ptr](int v) { *ptr = v; }};
    }
    void bindInt(std::string key, std::function<int()> get, std::function<void(int)> set = {}) {
        ints_[std::move(key)] = {std::move(get), std::move(set)};
    }
    void bindString(std::string key, std::string *ptr) {
        if (!ptr)
            return;
        strings_[std::move(key)] = {[ptr] { return *ptr; },
                                    [ptr](const std::string &v) { *ptr = v; }};
    }
    void bindString(std::string key, std::function<std::string()> get,
                    std::function<void(const std::string &)> set = {}) {
        strings_[std::move(key)] = {std::move(get), std::move(set)};
    }
    void bindCustom(std::string id, std::function<void(UiContext &, UiRect)> fn) {
        custom_[std::move(id)] = std::move(fn);
    }

    void clear() {
        clicks_.clear();
        visible_.clear();
        texts_.clear();
        floats_.clear();
        bools_.clear();
        ints_.clear();
        strings_.clear();
        custom_.clear();
    }

  private:
    friend class UiDocument;
    std::unordered_map<std::string, std::function<void()>> clicks_;
    std::unordered_map<std::string, std::function<bool()>> visible_;
    std::unordered_map<std::string, std::function<std::string()>> texts_;
    std::unordered_map<std::string, FloatBinding> floats_;
    std::unordered_map<std::string, BoolBinding> bools_;
    std::unordered_map<std::string, IntBinding> ints_;
    std::unordered_map<std::string, StringBinding> strings_;
    std::unordered_map<std::string, std::function<void(UiContext &, UiRect)>> custom_;
};

class UiDocument;

struct UiDocumentLoadResult {
    bool ok = false;
    std::string error;
    std::unique_ptr<UiDocument> document;
    explicit operator bool() const { return ok && document != nullptr; }
};

/// Declarative data-driven JSON UI document rendered directly through `UiContext` (pure SosCore).
/// Supports round-trip serialization, AssetPaths-sandboxed fonts/textures, C++ `UiBindings`,
/// embedded `custom` immediate-mode slots, and atomic `reloadIfModified()`.
class UiDocument {
  public:
    int version = 1;
    std::string themeName = "darkGlass";
    std::map<std::string, UiFontDecl> fontDecls;
    std::map<std::string, std::string> textureDecls;
    std::vector<UiNode> nodes;

    static UiDocumentLoadResult parse(std::string_view json,
                                      const std::filesystem::path &baseDir = {},
                                      AssetCache *cache = nullptr);
    static UiDocumentLoadResult loadFile(const std::filesystem::path &path,
                                         AssetCache *cache = nullptr);

    std::string serialize() const;
    bool saveFile(const std::filesystem::path &path) const;

    /// Checks file modification timestamp and atomically reloads if changed; keeps the current
    /// valid document untouched if the edited file contains a syntax or validation error.
    bool reloadIfModified(AssetCache *cache = nullptr);

    void draw(UiContext &ui, const UiBindings &bindings = {});
    /// Clears cached fallback widget state so edited node defaults take effect immediately.
    void resetState() {
        scrollState_.clear();
        floatState_.clear();
        boolState_.clear();
        intState_.clear();
        stringState_.clear();
    }

    FontAssetPtr font(std::string_view name) const;
    TextureImagePtr texture(std::string_view name) const;
    std::size_t nodeCount() const;
    const std::filesystem::path &sourcePath() const { return sourcePath_; }

  private:
    std::filesystem::path sourcePath_;
    std::filesystem::file_time_type lastWrite_{};
    bool hasLastWrite_ = false;

    std::unordered_map<std::string, FontAssetPtr> loadedFonts_;
    std::unordered_map<std::string, TextureImagePtr> loadedTextures_;

    // Fallback per-node state when a control isn't externally bound via UiBindings:
    std::unordered_map<std::string, float> scrollState_;
    std::unordered_map<std::string, float> floatState_;
    std::unordered_map<std::string, bool> boolState_;
    std::unordered_map<std::string, int> intState_;
    std::unordered_map<std::string, std::string> stringState_;

    void loadDeclaredAssets(const std::filesystem::path &baseDir, AssetCache *cache);
    void drawNode(UiContext &ui, const UiNode &node, const UiBindings &bindings, int siblingIndex);
};

} // namespace sos
