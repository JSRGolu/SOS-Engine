#include "game/UiDocument.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/TextureLoader.hpp"
#include "scene/JsonHelpers.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace sos {
namespace {

constexpr std::size_t kMaxUiJsonBytes = 8ull * 1024ull * 1024ull;
constexpr std::size_t kMaxUiNodes = 8192u;
constexpr int kMaxUiDepth = 64;

bool isSafeSliderFormat(std::string_view fmt) {
    if (fmt.empty())
        return false;
    bool hasSpec = false;
    std::size_t i = 0;
    const std::size_t n = fmt.size();
    while (i < n) {
        if (fmt[i] != '%') {
            ++i;
            continue;
        }
        if (i + 1 >= n)
            return false;
        if (fmt[i + 1] == '%') {
            i += 2;
            continue;
        }
        if (hasSpec)
            return false;
        hasSpec = true;
        ++i;
        while (i < n && (fmt[i] == '+' || fmt[i] == '-' || fmt[i] == ' ' || fmt[i] == '#' ||
                         fmt[i] == '0')) {
            ++i;
        }
        int widthDigits = 0;
        while (i < n && fmt[i] >= '0' && fmt[i] <= '9') {
            if (++widthDigits > 2)
                return false;
            ++i;
        }
        if (i < n && fmt[i] == '.') {
            ++i;
            int precDigits = 0;
            while (i < n && fmt[i] >= '0' && fmt[i] <= '9') {
                if (++precDigits > 2)
                    return false;
                ++i;
            }
        }
        if (i >= n)
            return false;
        char c = fmt[i];
        if (c != 'f' && c != 'F' && c != 'e' && c != 'E' && c != 'g' && c != 'G' && c != 'd')
            return false;
        ++i;
    }
    return true;
}

bool isSafeRelativeAssetPath(std::string_view raw) {
    if (raw.empty())
        return false;
    for (char ch : raw) {
        if (ch == '\0')
            return false;
    }
    if (raw[0] == '/' || raw[0] == '\\')
        return false;
    if (raw.size() >= 2 && std::isalpha(static_cast<unsigned char>(raw[0])) && raw[1] == ':')
        return false;
    auto decoded = AssetPaths::percentDecode(raw);
    if (!decoded)
        return false;
    const std::string &s = *decoded;
    if (s.empty() || s[0] == '/' || s[0] == '\\')
        return false;
    if (s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':')
        return false;
    // Check every path segment for ".." traversal.
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t sep = s.find_first_of("/\\", pos);
        std::string_view seg =
            (sep == std::string::npos) ? std::string_view(s).substr(pos)
                                       : std::string_view(s).substr(pos, sep - pos);
        if (seg == "..")
            return false;
        if (sep == std::string::npos)
            break;
        pos = sep + 1;
    }
    return true;
}

std::string toLowerCopy(std::string_view sv) {
    std::string out(sv);
    for (char &c : out)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool parseNodeType(std::string_view name, UiNodeType &out) {
    const std::string low = toLowerCopy(name);
    if (low == "panel") out = UiNodeType::Panel;
    else if (low == "modal") out = UiNodeType::Modal;
    else if (low == "vstack") out = UiNodeType::VStack;
    else if (low == "hstack") out = UiNodeType::HStack;
    else if (low == "row") out = UiNodeType::Row;
    else if (low == "grid") out = UiNodeType::Grid;
    else if (low == "scrollarea") out = UiNodeType::ScrollArea;
    else if (low == "label") out = UiNodeType::Label;
    else if (low == "wrappedtext") out = UiNodeType::WrappedText;
    else if (low == "valuerow") out = UiNodeType::ValueRow;
    else if (low == "badge") out = UiNodeType::Badge;
    else if (low == "separator") out = UiNodeType::Separator;
    else if (low == "spacing") out = UiNodeType::Spacing;
    else if (low == "button") out = UiNodeType::Button;
    else if (low == "image") out = UiNodeType::Image;
    else if (low == "imagebutton") out = UiNodeType::ImageButton;
    else if (low == "toggle") out = UiNodeType::Toggle;
    else if (low == "checkbox") out = UiNodeType::Checkbox;
    else if (low == "slider") out = UiNodeType::Slider;
    else if (low == "cycle") out = UiNodeType::Cycle;
    else if (low == "dropdown") out = UiNodeType::Dropdown;
    else if (low == "tabs") out = UiNodeType::Tabs;
    else if (low == "textinput") out = UiNodeType::TextInput;
    else if (low == "progressbar") out = UiNodeType::ProgressBar;
    else if (low == "radialgauge") out = UiNodeType::RadialGauge;
    else if (low == "collapsingheader") out = UiNodeType::CollapsingHeader;
    else if (low == "custom") out = UiNodeType::Custom;
    else return false;
    return true;
}

const char *nodeTypeName(UiNodeType t) {
    switch (t) {
    case UiNodeType::Panel: return "panel";
    case UiNodeType::Modal: return "modal";
    case UiNodeType::VStack: return "vstack";
    case UiNodeType::HStack: return "hstack";
    case UiNodeType::Row: return "row";
    case UiNodeType::Grid: return "grid";
    case UiNodeType::ScrollArea: return "scrollArea";
    case UiNodeType::Label: return "label";
    case UiNodeType::WrappedText: return "wrappedText";
    case UiNodeType::ValueRow: return "valueRow";
    case UiNodeType::Badge: return "badge";
    case UiNodeType::Separator: return "separator";
    case UiNodeType::Spacing: return "spacing";
    case UiNodeType::Button: return "button";
    case UiNodeType::Image: return "image";
    case UiNodeType::ImageButton: return "imageButton";
    case UiNodeType::Toggle: return "toggle";
    case UiNodeType::Checkbox: return "checkbox";
    case UiNodeType::Slider: return "slider";
    case UiNodeType::Cycle: return "cycle";
    case UiNodeType::Dropdown: return "dropdown";
    case UiNodeType::Tabs: return "tabs";
    case UiNodeType::TextInput: return "textInput";
    case UiNodeType::ProgressBar: return "progressBar";
    case UiNodeType::RadialGauge: return "radialGauge";
    case UiNodeType::CollapsingHeader: return "collapsingHeader";
    case UiNodeType::Custom: return "custom";
    }
    return "panel";
}

std::optional<UiAnchor> parseAnchor(std::string_view name) {
    const std::string low = toLowerCopy(name);
    if (low == "topleft") return UiAnchor::TopLeft;
    if (low == "topcenter") return UiAnchor::TopCenter;
    if (low == "topright") return UiAnchor::TopRight;
    if (low == "centerleft") return UiAnchor::CenterLeft;
    if (low == "center") return UiAnchor::Center;
    if (low == "centerright") return UiAnchor::CenterRight;
    if (low == "bottomleft") return UiAnchor::BottomLeft;
    if (low == "bottomcenter") return UiAnchor::BottomCenter;
    if (low == "bottomright") return UiAnchor::BottomRight;
    if (low == "stretch") return UiAnchor::Stretch;
    return std::nullopt;
}

const char *anchorName(UiAnchor a) {
    switch (a) {
    case UiAnchor::TopLeft: return "topLeft";
    case UiAnchor::TopCenter: return "topCenter";
    case UiAnchor::TopRight: return "topRight";
    case UiAnchor::CenterLeft: return "centerLeft";
    case UiAnchor::Center: return "center";
    case UiAnchor::CenterRight: return "centerRight";
    case UiAnchor::BottomLeft: return "bottomLeft";
    case UiAnchor::BottomCenter: return "bottomCenter";
    case UiAnchor::BottomRight: return "bottomRight";
    case UiAnchor::Stretch: return "stretch";
    }
    return "topLeft";
}

std::optional<Vec3> parseVec3(const nlohmann::json *j) {
    if (!j || !j->is_array() || j->size() < 3)
        return std::nullopt;
    auto num = [](const nlohmann::json &v) { return v.is_number() ? v.get<float>() : 1.f; };
    return Vec3{num((*j)[0]), num((*j)[1]), num((*j)[2])};
}

UiTheme resolveThemePreset(std::string_view name) {
    const std::string low = toLowerCopy(name);
    if (low == "light") return UiTheme::light();
    if (low == "minimal") return UiTheme::minimal();
    if (low == "highcontrast") return UiTheme::highContrast();
    return UiTheme::darkGlass();
}

const nlohmann::json *jGet(const nlohmann::json &obj, const char *key) {
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &(*it);
}

bool parseNode(const nlohmann::json &j, UiNode &out, std::size_t &totalNodes, int depth,
               std::string &err) {
    if (!j.is_object())
        return err = "node must be an object", false;
    if (depth > kMaxUiDepth)
        return err = "UI node tree exceeds max depth (64)", false;
    if (++totalNodes > kMaxUiNodes)
        return err = "UI document exceeds max node budget (8192)", false;

    const auto *typeJ = jGet(j, "type");
    if (!typeJ || !typeJ->is_string() || !parseNodeType(typeJ->get<std::string>(), out.type))
        return err = "invalid or missing UI node type", false;

    auto readStr = [&](const char *k, std::string &dst) {
        if (const auto *v = jGet(j, k); v && v->is_string())
            dst = v->get<std::string>();
    };
    auto readNum = [&](const char *k, float &dst) {
        if (const auto *v = jGet(j, k); v && v->is_number())
            dst = v->get<float>();
    };
    auto readBool = [&](const char *k, bool &dst) {
        if (const auto *v = jGet(j, k); v && v->is_boolean())
            dst = v->get<bool>();
    };

    readStr("id", out.id);
    readStr("title", out.title);
    readStr("label", out.label);
    readStr("text", out.text);
    readStr("placeholder", out.placeholder);
    readStr("tooltip", out.tooltip);
    readStr("font", out.fontRef);
    readStr("texture", out.textureRef);
    readStr("format", out.format);
    if (!out.format.empty() && !isSafeSliderFormat(out.format))
        out.format = "%.2f";

    if (const auto *v = jGet(j, "anchor"); v && v->is_string())
        out.anchor = parseAnchor(v->get<std::string>());
    if (const auto *v = jGet(j, "mode"); v && v->is_string()) {
        std::string low = toLowerCopy(v->get<std::string>());
        if (low == "passive") out.panelMode = UiPanelMode::Passive;
        else if (low == "frameless" || low == "framelesspassive")
            out.panelMode = UiPanelMode::FramelessPassive;
        else out.panelMode = UiPanelMode::Interactive;
    } else if (out.anchor && *out.anchor == UiAnchor::Stretch && out.title.empty()) {
        out.panelMode = UiPanelMode::FramelessPassive;
    }

    readNum("x", out.x);
    readNum("y", out.y);
    readNum("w", out.w);
    readNum("h", out.h);
    readNum("offsetX", out.offsetX);
    readNum("offsetY", out.offsetY);
    readNum("gap", out.gap);
    readNum("padding", out.padding);
    if (const auto *v = jGet(j, "columns"); v && v->is_number())
        out.columns = std::max(1, v->get<int>());
    readBool("equalWidth", out.equalWidth);
    readBool("dimBackdrop", out.dimBackdrop);
    readBool("scrollable", out.scrollable);

    out.color = parseVec3(jGet(j, "color"));
    out.textColor = parseVec3(jGet(j, "textColor"));
    out.accent = parseVec3(jGet(j, "accent"));
    if (const auto *v = jGet(j, "panelAlpha"); v && v->is_number())
        out.panelAlpha = v->get<float>();
    if (const auto *v = jGet(j, "cornerRadius"); v && v->is_number())
        out.cornerRadius = v->get<float>();
    readNum("radius", out.radius);
    readNum("scale", out.scale);
    readBool("muted", out.muted);
    readBool("highlighted", out.highlighted);
    readBool("visible", out.visible);

    if (const auto *v = jGet(j, "value")) {
        if (v->is_number()) {
            out.floatValue = v->get<float>();
            out.intValue = v->get<int>();
        } else if (v->is_boolean()) {
            out.boolValue = v->get<bool>();
        } else if (v->is_string()) {
            out.text = v->get<std::string>();
        }
    }
    readNum("min", out.minValue);
    readNum("max", out.maxValue);
    readNum("step", out.step);
    if (const auto *v = jGet(j, "maxLength"); v && v->is_number())
        out.maxLength = std::clamp<std::size_t>(std::size_t(std::max(1, v->get<int>())), 1u, 1024u);

    if (const auto *v = jGet(j, "options"); v && v->is_array()) {
        for (const auto &el : *v) {
            if (el.is_string())
                out.options.push_back(el.get<std::string>());
        }
    }

    readStr("bindVisible", out.bindVisible);
    readStr("bindText", out.bindText);
    readStr("bindFloat", out.bindFloat);
    readStr("bindBool", out.bindBool);
    readStr("bindInt", out.bindInt);
    readStr("bindString", out.bindString);

    if (const auto *ch = jGet(j, "children"); ch && ch->is_array()) {
        out.children.reserve(ch->size());
        for (const auto &cj : *ch) {
            UiNode child;
            if (!parseNode(cj, child, totalNodes, depth + 1, err))
                return false;
            out.children.push_back(std::move(child));
        }
    }
    return true;
}

std::string jsonEsc(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

void writeVec3(std::ostringstream &os, Vec3 c) {
    os << "[" << c.x << ", " << c.y << ", " << c.z << "]";
}

void writeIndent(std::ostringstream &os, int ind) {
    for (int i = 0; i < ind; ++i)
        os << "  ";
}

void serializeNode(std::ostringstream &os, const UiNode &n, int ind) {
    os << "{\n";
    bool first = true;
    auto field = [&](const char *key) {
        if (!first)
            os << ",\n";
        first = false;
        writeIndent(os, ind + 1);
        os << jsonEsc(key) << ": ";
    };

    field("type"); os << jsonEsc(nodeTypeName(n.type));
    if (!n.id.empty()) { field("id"); os << jsonEsc(n.id); }
    if (!n.title.empty()) { field("title"); os << jsonEsc(n.title); }
    if (!n.label.empty()) { field("label"); os << jsonEsc(n.label); }
    if (!n.text.empty()) { field("text"); os << jsonEsc(n.text); }
    if (!n.placeholder.empty()) { field("placeholder"); os << jsonEsc(n.placeholder); }
    if (!n.tooltip.empty()) { field("tooltip"); os << jsonEsc(n.tooltip); }
    if (n.anchor) { field("anchor"); os << jsonEsc(anchorName(*n.anchor)); }
    if (n.panelMode == UiPanelMode::Passive) { field("mode"); os << "\"passive\""; }
    else if (n.panelMode == UiPanelMode::FramelessPassive) { field("mode"); os << "\"frameless\""; }
    else if (n.type == UiNodeType::Panel && n.panelMode == UiPanelMode::Interactive) {
        field("mode"); os << "\"interactive\"";
    }
    if (n.x != 0.f) { field("x"); os << n.x; }
    if (n.y != 0.f) { field("y"); os << n.y; }
    if (n.w != 0.f) { field("w"); os << n.w; }
    if (n.h != 0.f) { field("h"); os << n.h; }
    if (n.offsetX != 0.f) { field("offsetX"); os << n.offsetX; }
    if (n.offsetY != 0.f) { field("offsetY"); os << n.offsetY; }
    if (n.gap >= 0.f) { field("gap"); os << n.gap; }
    if (n.padding != 0.f) { field("padding"); os << n.padding; }
    if (n.type == UiNodeType::Grid || n.type == UiNodeType::Row) {
        field("columns"); os << n.columns;
    }
    if (n.equalWidth) { field("equalWidth"); os << "true"; }
    if (!n.dimBackdrop) { field("dimBackdrop"); os << "false"; }
    if (n.scrollable) { field("scrollable"); os << "true"; }
    if (!n.fontRef.empty()) { field("font"); os << jsonEsc(n.fontRef); }
    if (!n.textureRef.empty()) { field("texture"); os << jsonEsc(n.textureRef); }
    if (n.color) { field("color"); writeVec3(os, *n.color); }
    if (n.textColor) { field("textColor"); writeVec3(os, *n.textColor); }
    if (n.accent) { field("accent"); writeVec3(os, *n.accent); }
    if (n.panelAlpha) { field("panelAlpha"); os << *n.panelAlpha; }
    if (n.cornerRadius) { field("cornerRadius"); os << *n.cornerRadius; }
    if (n.radius != 0.f) { field("radius"); os << n.radius; }
    if (n.scale != 0.f) { field("scale"); os << n.scale; }
    if (n.muted) { field("muted"); os << "true"; }
    if (n.highlighted) { field("highlighted"); os << "true"; }
    if (!n.visible) { field("visible"); os << "false"; }
    if (n.type == UiNodeType::Slider) {
        field("value"); os << n.floatValue;
        field("min"); os << n.minValue;
        field("max"); os << n.maxValue;
        if (n.step != 0.f) { field("step"); os << n.step; }
        if (!n.format.empty()) { field("format"); os << jsonEsc(n.format); }
    } else if (n.type == UiNodeType::ProgressBar || n.type == UiNodeType::RadialGauge) {
        if (n.floatValue != 0.f) { field("value"); os << n.floatValue; }
    } else if (n.type == UiNodeType::Toggle || n.type == UiNodeType::Checkbox ||
               n.type == UiNodeType::CollapsingHeader) {
        if (n.boolValue) { field("value"); os << "true"; }
    } else if (n.type == UiNodeType::Cycle || n.type == UiNodeType::Dropdown ||
               n.type == UiNodeType::Tabs) {
        if (n.intValue != 0) { field("value"); os << n.intValue; }
    }
    if (n.type == UiNodeType::TextInput && n.maxLength != 64) {
        field("maxLength"); os << n.maxLength;
    }
    if (!n.options.empty()) {
        field("options");
        os << "[";
        for (std::size_t i = 0; i < n.options.size(); ++i) {
            if (i) os << ", ";
            os << jsonEsc(n.options[i]);
        }
        os << "]";
    }
    if (!n.bindVisible.empty()) { field("bindVisible"); os << jsonEsc(n.bindVisible); }
    if (!n.bindText.empty()) { field("bindText"); os << jsonEsc(n.bindText); }
    if (!n.bindFloat.empty()) { field("bindFloat"); os << jsonEsc(n.bindFloat); }
    if (!n.bindBool.empty()) { field("bindBool"); os << jsonEsc(n.bindBool); }
    if (!n.bindInt.empty()) { field("bindInt"); os << jsonEsc(n.bindInt); }
    if (!n.bindString.empty()) { field("bindString"); os << jsonEsc(n.bindString); }

    if (!n.children.empty()) {
        field("children");
        os << "[\n";
        for (std::size_t i = 0; i < n.children.size(); ++i) {
            writeIndent(os, ind + 2);
            serializeNode(os, n.children[i], ind + 2);
            if (i + 1 < n.children.size())
                os << ",";
            os << "\n";
        }
        writeIndent(os, ind + 1);
        os << "]";
    }
    os << "\n";
    writeIndent(os, ind);
    os << "}";
}

std::size_t countNodesRec(const std::vector<UiNode> &list) {
    std::size_t n = list.size();
    for (const auto &c : list)
        n += countNodesRec(c.children);
    return n;
}

thread_local std::vector<std::string> gDrawPathStack;

struct DrawPathGuard {
    explicit DrawPathGuard(std::string key) { gDrawPathStack.push_back(std::move(key)); }
    ~DrawPathGuard() { gDrawPathStack.pop_back(); }
};

struct DrawTreeResetGuard {
    std::vector<std::string> prev;
    DrawTreeResetGuard() { std::swap(prev, gDrawPathStack); }
    ~DrawTreeResetGuard() { std::swap(prev, gDrawPathStack); }
};

} // namespace

UiDocumentLoadResult UiDocument::parse(std::string_view json, const std::filesystem::path &baseDir,
                                       AssetCache *cache) {
    UiDocumentLoadResult res;
    if (json.empty()) {
        res.error = "Empty UI JSON";
        return res;
    }
    if (json.size() > kMaxUiJsonBytes) {
        res.error = "UI JSON exceeds 8 MiB safety limit";
        return res;
    }

    nlohmann::json root;
    try {
        root = nlohmann::json::parse(json);
    } catch (const std::exception &e) {
        res.error = std::string("JSON parse error: ") + e.what();
        return res;
    }
    if (!root.is_object()) {
        res.error = "UI JSON root must be an object";
        return res;
    }

    auto doc = std::make_unique<UiDocument>();
    if (const auto *v = jGet(root, "version"); v && v->is_number())
        doc->version = v->get<int>();
    if (const auto *v = jGet(root, "theme"); v && v->is_string())
        doc->themeName = v->get<std::string>();

    if (const auto *fontsJ = jGet(root, "fonts"); fontsJ && fontsJ->is_object()) {
        for (auto it = fontsJ->begin(); it != fontsJ->end(); ++it) {
            UiFontDecl decl;
            if (it.value().is_string()) {
                decl.path = it.value().get<std::string>();
            } else if (it.value().is_object()) {
                if (const auto *pv = jGet(it.value(), "path"); pv && pv->is_string())
                    decl.path = pv->get<std::string>();
                if (const auto *sv = jGet(it.value(), "size"); sv && sv->is_number())
                    decl.size = sv->get<float>();
            }
            if (!isSafeRelativeAssetPath(decl.path)) {
                res.error = "Unsafe or invalid font asset path: " + decl.path;
                return res;
            }
            doc->fontDecls[it.key()] = std::move(decl);
        }
    }

    if (const auto *texJ = jGet(root, "textures"); texJ && texJ->is_object()) {
        for (auto it = texJ->begin(); it != texJ->end(); ++it) {
            if (!it.value().is_string() ||
                !isSafeRelativeAssetPath(it.value().get<std::string>())) {
                res.error = "Unsafe or invalid texture asset path for key: " + it.key();
                return res;
            }
            doc->textureDecls[it.key()] = it.value().get<std::string>();
        }
    }

    std::size_t totalNodes = 0;
    if (const auto *nodesJ = jGet(root, "nodes"); nodesJ && nodesJ->is_array()) {
        for (const auto &nj : *nodesJ) {
            UiNode node;
            if (!parseNode(nj, node, totalNodes, 0, res.error))
                return res;
            doc->nodes.push_back(std::move(node));
        }
    }

    if (!baseDir.empty())
        doc->loadDeclaredAssets(baseDir, cache);

    res.ok = true;
    res.document = std::move(doc);
    return res;
}

void UiDocument::loadDeclaredAssets(const std::filesystem::path &baseDir, AssetCache *cache) {
    loadedFonts_.clear();
    loadedTextures_.clear();
    for (const auto &[name, decl] : fontDecls) {
        auto safe = AssetPaths::resolveWithin(baseDir, decl.path, false);
        if (!safe)
            continue;
        auto loaded = cache ? cache->font(*safe, decl.size) : FontLoader::load(*safe, decl.size);
        if (loaded)
            loadedFonts_[name] = std::move(loaded.value);
    }
    for (const auto &[name, rel] : textureDecls) {
        auto safe = AssetPaths::resolveWithin(baseDir, rel, false);
        if (!safe)
            continue;
        auto loaded = cache ? cache->texture(*safe, true, true)
                            : TextureLoader::loadAlbedo(*safe, true);
        if (loaded)
            loadedTextures_[name] = std::move(loaded.value);
    }
}

UiDocumentLoadResult UiDocument::loadFile(const std::filesystem::path &path, AssetCache *cache) {
    UiDocumentLoadResult res;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        res.error = "Could not open UI file: " + AssetPaths::pathToUtf8(path);
        return res;
    }
    auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz == 0 || fsz > kMaxUiJsonBytes) {
        res.error = "UI file empty or exceeds size limit: " + AssetPaths::pathToUtf8(path);
        return res;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        res.error = "Failed reading UI file: " + AssetPaths::pathToUtf8(path);
        return res;
    }
    std::string text(static_cast<std::size_t>(fsz), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(fsz))) {
        res.error = "Failed reading UI file contents";
        return res;
    }
    res = parse(text, path.parent_path(), cache);
    if (res) {
        res.document->sourcePath_ = path;
        auto wt = std::filesystem::last_write_time(path, ec);
        if (!ec) {
            res.document->lastWrite_ = wt;
            res.document->hasLastWrite_ = true;
        }
    }
    return res;
}

bool UiDocument::reloadIfModified(AssetCache *cache) {
    if (sourcePath_.empty())
        return false;
    std::error_code ec;
    auto wt = std::filesystem::last_write_time(sourcePath_, ec);
    if (ec)
        return false;
    if (hasLastWrite_ && wt == lastWrite_)
        return false;
    auto reloaded = loadFile(sourcePath_, cache);
    if (!reloaded)
        return false; // Keep previous valid document active on mid-edit syntax error.

    version = reloaded.document->version;
    themeName = std::move(reloaded.document->themeName);
    fontDecls = std::move(reloaded.document->fontDecls);
    textureDecls = std::move(reloaded.document->textureDecls);
    nodes = std::move(reloaded.document->nodes);
    loadedFonts_ = std::move(reloaded.document->loadedFonts_);
    loadedTextures_ = std::move(reloaded.document->loadedTextures_);
    lastWrite_ = wt;
    hasLastWrite_ = true;
    return true;
}

std::string UiDocument::serialize() const {
    std::ostringstream os;
    os << "{\n";
    os << "  \"version\": " << version << ",\n";
    os << "  \"theme\": " << jsonEsc(themeName);
    if (!fontDecls.empty()) {
        os << ",\n  \"fonts\": {\n";
        std::size_t i = 0;
        for (const auto &[k, d] : fontDecls) {
            os << "    " << jsonEsc(k) << ": { \"path\": " << jsonEsc(d.path)
               << ", \"size\": " << d.size << " }";
            if (++i < fontDecls.size())
                os << ",";
            os << "\n";
        }
        os << "  }";
    }
    if (!textureDecls.empty()) {
        os << ",\n  \"textures\": {\n";
        std::size_t i = 0;
        for (const auto &[k, p] : textureDecls) {
            os << "    " << jsonEsc(k) << ": " << jsonEsc(p);
            if (++i < textureDecls.size())
                os << ",";
            os << "\n";
        }
        os << "  }";
    }
    os << ",\n  \"nodes\": [\n";
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        writeIndent(os, 2);
        serializeNode(os, nodes[i], 2);
        if (i + 1 < nodes.size())
            os << ",";
        os << "\n";
    }
    os << "  ]\n}\n";
    return os.str();
}

bool UiDocument::saveFile(const std::filesystem::path &path) const {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    std::string data = serialize();
    out.write(data.data(), std::streamsize(data.size()));
    return bool(out);
}

FontAssetPtr UiDocument::font(std::string_view name) const {
    auto it = loadedFonts_.find(std::string(name));
    return it == loadedFonts_.end() ? nullptr : it->second;
}

TextureImagePtr UiDocument::texture(std::string_view name) const {
    auto it = loadedTextures_.find(std::string(name));
    return it == loadedTextures_.end() ? nullptr : it->second;
}

std::size_t UiDocument::nodeCount() const { return countNodesRec(nodes); }

void UiDocument::draw(UiContext &ui, const UiBindings &bindings) {
    DrawTreeResetGuard pathGuard;
    UiTheme base = resolveThemePreset(themeName);
    if (auto defaultFont = font("default"))
        base.font = defaultFont;
    ui.pushTheme(base);
    for (std::size_t i = 0; i < nodes.size(); ++i)
        drawNode(ui, nodes[i], bindings, int(i));
    ui.popTheme();
}

void UiDocument::drawNode(UiContext &ui, const UiNode &node, const UiBindings &bindings,
                          int siblingIndex) {
    const std::string parentPath =
        gDrawPathStack.empty() ? std::string{} : gDrawPathStack.back();
    const std::string nodeKey =
        node.id.empty()
            ? (parentPath.empty()
                   ? (std::string(nodeTypeName(node.type)) + "#" + std::to_string(siblingIndex))
                   : (parentPath + "#" + std::to_string(siblingIndex)))
            : node.id;
    DrawPathGuard nodePathGuard(nodeKey);

    // Visibility check (static + dynamic bindVisible):
    bool isVisible = node.visible;
    const std::string &visKey = node.bindVisible.empty() ? node.id : node.bindVisible;
    if (!visKey.empty()) {
        if (auto it = bindings.visible_.find(visKey); it != bindings.visible_.end() && it->second)
            isVisible = it->second();
    }
    if (!isVisible)
        return;

    // Scoped per-node style overrides:
    const bool hasStyleOverride =
        !node.fontRef.empty() || node.accent || node.panelAlpha || node.cornerRadius;
    if (hasStyleOverride) {
        UiTheme themed = ui.theme();
        if (!node.fontRef.empty()) {
            if (auto f = font(node.fontRef))
                themed.font = f;
        }
        if (node.accent) {
            themed.accent = *node.accent;
            themed.accentDark = *node.accent * 0.65f;
        }
        if (node.panelAlpha)
            themed.panelAlpha = *node.panelAlpha;
        if (node.cornerRadius)
            themed.cornerRadius = *node.cornerRadius;
        ui.pushTheme(themed);
    }

    auto resolveText = [&](const std::string &fallback) -> std::string {
        const std::string &tk = node.bindText.empty() ? node.id : node.bindText;
        if (!tk.empty()) {
            if (auto it = bindings.texts_.find(tk); it != bindings.texts_.end() && it->second)
                return it->second();
        }
        return fallback;
    };

    auto resolveFloat = [&]() -> float {
        const std::string &fk = node.bindFloat.empty() ? node.id : node.bindFloat;
        if (!fk.empty()) {
            if (auto it = bindings.floats_.find(fk); it != bindings.floats_.end() && it->second.get)
                return it->second.get();
        }
        auto [it, ins] = floatState_.try_emplace(nodeKey, node.floatValue);
        return it->second;
    };
    auto commitFloat = [&](float v) {
        const std::string &fk = node.bindFloat.empty() ? node.id : node.bindFloat;
        if (!fk.empty()) {
            if (auto it = bindings.floats_.find(fk); it != bindings.floats_.end() && it->second.set) {
                it->second.set(v);
                return;
            }
        }
        floatState_[nodeKey] = v;
    };

    auto resolveBool = [&]() -> bool {
        const std::string &bk = node.bindBool.empty() ? node.id : node.bindBool;
        if (!bk.empty()) {
            if (auto it = bindings.bools_.find(bk); it != bindings.bools_.end() && it->second.get)
                return it->second.get();
        }
        auto [it, ins] = boolState_.try_emplace(nodeKey, node.boolValue);
        return it->second;
    };
    auto commitBool = [&](bool v) {
        const std::string &bk = node.bindBool.empty() ? node.id : node.bindBool;
        if (!bk.empty()) {
            if (auto it = bindings.bools_.find(bk); it != bindings.bools_.end() && it->second.set) {
                it->second.set(v);
                return;
            }
        }
        boolState_[nodeKey] = v;
    };

    auto resolveInt = [&]() -> int {
        const std::string &ik = node.bindInt.empty() ? node.id : node.bindInt;
        if (!ik.empty()) {
            if (auto it = bindings.ints_.find(ik); it != bindings.ints_.end() && it->second.get)
                return it->second.get();
        }
        auto [it, ins] = intState_.try_emplace(nodeKey, node.intValue);
        return it->second;
    };
    auto commitInt = [&](int v) {
        const std::string &ik = node.bindInt.empty() ? node.id : node.bindInt;
        if (!ik.empty()) {
            if (auto it = bindings.ints_.find(ik); it != bindings.ints_.end() && it->second.set) {
                it->second.set(v);
                return;
            }
        }
        intState_[nodeKey] = v;
    };

    auto resolveString = [&]() -> std::string {
        const std::string &sk = node.bindString.empty() ? node.id : node.bindString;
        if (!sk.empty()) {
            if (auto it = bindings.strings_.find(sk); it != bindings.strings_.end() && it->second.get)
                return it->second.get();
        }
        auto [it, ins] = stringState_.try_emplace(nodeKey, node.text);
        return it->second;
    };
    auto commitString = [&](const std::string &v) {
        const std::string &sk = node.bindString.empty() ? node.id : node.bindString;
        if (!sk.empty()) {
            if (auto it = bindings.strings_.find(sk); it != bindings.strings_.end() && it->second.set) {
                it->second.set(v);
                return;
            }
        }
        stringState_[nodeKey] = v;
    };

    auto fireClick = [&]() {
        if (!node.id.empty()) {
            if (auto it = bindings.clicks_.find(node.id); it != bindings.clicks_.end() && it->second)
                it->second();
        }
    };

    auto drawChildren = [&]() {
        for (std::size_t i = 0; i < node.children.size(); ++i)
            drawNode(ui, node.children[i], bindings, int(i));
    };

    switch (node.type) {
    case UiNodeType::Panel: {
        float *scrollPtr = node.scrollable ? &scrollState_[nodeKey] : nullptr;
        bool open = node.anchor
                        ? ui.beginAnchoredPanel(nodeKey, *node.anchor, node.w, node.h, node.offsetX,
                                                node.offsetY, node.title, node.panelMode, 0.f,
                                                scrollPtr)
                        : ui.beginPanel(nodeKey, node.x, node.y, node.w, node.h, node.title, 0.f,
                                        scrollPtr, node.panelMode);
        if (open) {
            drawChildren();
            ui.endPanel();
        }
        break;
    }
    case UiNodeType::Modal: {
        bool open = resolveBool();
        if (ui.beginModal(nodeKey, node.w > 0.f ? node.w : 380.f, node.h > 0.f ? node.h : 220.f,
                          node.title, &open, node.dimBackdrop)) {
            drawChildren();
            ui.endModal();
        }
        commitBool(open);
        break;
    }
    case UiNodeType::VStack:
        if (ui.beginVStack(nodeKey, node.gap, node.padding)) {
            drawChildren();
            ui.endVStack();
        }
        break;
    case UiNodeType::HStack:
        if (node.equalWidth && !node.children.empty()) {
            ui.beginRow(int(node.children.size()), node.h);
            drawChildren();
            ui.endRow();
        } else if (ui.beginHStack(nodeKey, node.h, node.gap, node.padding)) {
            drawChildren();
            ui.endHStack();
        }
        break;
    case UiNodeType::Row:
        ui.beginRow(std::max(1, node.columns > 0 ? node.columns : int(node.children.size())), node.h);
        drawChildren();
        ui.endRow();
        break;
    case UiNodeType::Grid:
        if (ui.beginGrid(nodeKey, node.columns, node.h, node.gap)) {
            drawChildren();
            ui.endGrid();
        }
        break;
    case UiNodeType::ScrollArea:
        if (ui.beginScrollArea(nodeKey, node.w, node.h > 0.f ? node.h : 160.f,
                               scrollState_[nodeKey])) {
            drawChildren();
            ui.endScrollArea();
        }
        break;
    case UiNodeType::Label:
        ui.label(resolveText(node.text.empty() ? node.label : node.text),
                 node.scale > 0.f ? node.scale : 1.4f, node.muted);
        break;
    case UiNodeType::WrappedText:
        ui.wrappedText(resolveText(node.text.empty() ? node.label : node.text),
                       node.scale > 0.f ? node.scale : 1.3f, node.muted);
        break;
    case UiNodeType::ValueRow:
        ui.valueRow(node.label, resolveText(node.text), node.color.value_or(ui.theme().text));
        break;
    case UiNodeType::Badge:
        ui.badge(resolveText(node.text.empty() ? node.label : node.text),
                 node.color.value_or(ui.theme().accent),
                 node.textColor.value_or(Vec3{.06, .07, .08}));
        break;
    case UiNodeType::Separator:
        ui.separator();
        break;
    case UiNodeType::Spacing:
        ui.spacing(node.h > 0.f ? node.h : 6.f);
        break;
    case UiNodeType::Button:
        ui.pushId(nodeKey);
        if (ui.button(resolveText(node.label.empty() ? node.text : node.label), node.w,
                      node.highlighted))
            fireClick();
        ui.popId();
        break;
    case UiNodeType::Image:
        ui.image(texture(node.textureRef), node.w > 0.f ? node.w : 64.f,
                 node.h > 0.f ? node.h : 64.f, node.radius, node.color.value_or(Vec3{1, 1, 1}));
        break;
    case UiNodeType::ImageButton:
        if (ui.imageButton(nodeKey, texture(node.textureRef), node.w > 0.f ? node.w : 64.f,
                           node.h > 0.f ? node.h : 64.f, resolveText(node.label), node.highlighted,
                           node.radius > 0.f ? node.radius : ui.theme().cornerRadius))
            fireClick();
        break;
    case UiNodeType::Toggle: {
        bool v = resolveBool();
        ui.pushId(nodeKey);
        if (ui.toggle(node.label, v))
            commitBool(v);
        ui.popId();
        break;
    }
    case UiNodeType::Checkbox: {
        bool v = resolveBool();
        ui.pushId(nodeKey);
        if (ui.checkbox(node.label, v))
            commitBool(v);
        ui.popId();
        break;
    }
    case UiNodeType::Slider: {
        float v = resolveFloat();
        const char *safeFmt =
            (!node.format.empty() && isSafeSliderFormat(node.format)) ? node.format.c_str() : "%.2f";
        ui.pushId(nodeKey);
        if (ui.slider(node.label, v, node.minValue, node.maxValue, safeFmt, node.step))
            commitFloat(v);
        ui.popId();
        break;
    }
    case UiNodeType::Cycle: {
        int v = resolveInt();
        std::vector<std::string_view> views(node.options.begin(), node.options.end());
        ui.pushId(nodeKey);
        if (ui.cycle(node.label, v, views))
            commitInt(v);
        ui.popId();
        break;
    }
    case UiNodeType::Dropdown: {
        int v = resolveInt();
        std::vector<std::string_view> views(node.options.begin(), node.options.end());
        if (ui.dropdown(nodeKey, node.label, v, views))
            commitInt(v);
        break;
    }
    case UiNodeType::Tabs: {
        int v = resolveInt();
        std::vector<std::string_view> views(node.options.begin(), node.options.end());
        if (ui.tabs(nodeKey, v, views))
            commitInt(v);
        break;
    }
    case UiNodeType::TextInput: {
        std::string v = resolveString();
        if (ui.textInput(nodeKey, node.label, v, node.maxLength, node.placeholder))
            commitString(v);
        break;
    }
    case UiNodeType::ProgressBar:
        ui.progressBar(node.label, resolveFloat(), node.color.value_or(ui.theme().success),
                       resolveText(node.text));
        break;
    case UiNodeType::RadialGauge:
        ui.radialGauge(nodeKey, node.radius > 0.f ? node.radius : (node.w > 0.f ? node.w * 0.5f : 28.f),
                       resolveFloat(), node.color.value_or(ui.theme().success),
                       resolveText(node.text));
        break;
    case UiNodeType::CollapsingHeader: {
        bool open = resolveBool();
        if (ui.collapsingHeader(nodeKey, node.label, open))
            drawChildren();
        commitBool(open);
        break;
    }
    case UiNodeType::Custom: {
        UiRect slot = ui.allocateRect(node.w, node.h > 0.f ? node.h : 64.f);
        if (!node.id.empty()) {
            if (auto it = bindings.custom_.find(node.id); it != bindings.custom_.end() && it->second)
                it->second(ui, slot);
        }
        break;
    }
    }

    if (!node.tooltip.empty())
        ui.tooltip(node.tooltip);

    if (hasStyleOverride)
        ui.popTheme();
}

} // namespace sos
