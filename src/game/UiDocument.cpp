#include "game/UiDocument.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/TextureLoader.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <variant>

namespace sos {
namespace {

constexpr std::size_t kMaxUiJsonBytes = 8ull * 1024ull * 1024ull;
constexpr std::size_t kMaxUiNodes = 8192u;
constexpr int kMaxUiDepth = 64;

struct JsonVal {
    using Arr = std::vector<JsonVal>;
    using Obj = std::map<std::string, JsonVal>;
    std::variant<std::nullptr_t, bool, double, std::string, Arr, Obj> v{nullptr};

    bool isBool() const { return std::holds_alternative<bool>(v); }
    bool isNum() const { return std::holds_alternative<double>(v); }
    bool isStr() const { return std::holds_alternative<std::string>(v); }
    bool isArr() const { return std::holds_alternative<Arr>(v); }
    bool isObj() const { return std::holds_alternative<Obj>(v); }

    bool asBool(bool def = false) const { return isBool() ? std::get<bool>(v) : def; }
    double asNum(double def = 0.0) const {
        if (!isNum())
            return def;
        double d = std::get<double>(v);
        return std::isfinite(d) ? d : def;
    }
    const std::string &asStr() const {
        static const std::string empty;
        return isStr() ? std::get<std::string>(v) : empty;
    }
    const Arr &asArr() const {
        static const Arr empty;
        return isArr() ? std::get<Arr>(v) : empty;
    }
    const Obj &asObj() const {
        static const Obj empty;
        return isObj() ? std::get<Obj>(v) : empty;
    }
    const JsonVal *get(const std::string &k) const {
        if (!isObj())
            return nullptr;
        const auto &o = std::get<Obj>(v);
        auto it = o.find(k);
        return it == o.end() ? nullptr : &it->second;
    }
};

struct JsonParser {
    const char *p = nullptr;
    const char *end = nullptr;
    std::string err;

    void ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;
    }

    bool parseStr(std::string &out) {
        if (p >= end || *p != '"')
            return err = "expected '\"'", false;
        ++p;
        out.clear();
        while (p < end) {
            char c = *p++;
            if (c == '"')
                return true;
            if (c == '\\') {
                if (p >= end)
                    return err = "unterminated escape", false;
                char e = *p++;
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (end - p < 4)
                        return err = "short \\u escape", false;
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        char h = *p++;
                        unsigned d = 0;
                        if (h >= '0' && h <= '9') d = unsigned(h - '0');
                        else if (h >= 'a' && h <= 'f') d = unsigned(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') d = unsigned(h - 'A' + 10);
                        else return err = "invalid \\u hex", false;
                        code = (code << 4) | d;
                    }
                    if (code == 0)
                        out.push_back('\0');
                    else if (code < 0x80)
                        out.push_back(char(code));
                    else
                        out.push_back('?');
                    break;
                }
                default:
                    return err = "invalid escape", false;
                }
            } else {
                out.push_back(c);
            }
        }
        return err = "unterminated string", false;
    }

    bool parseVal(JsonVal &out, int depth = 0) {
        if (depth > 96)
            return err = "JSON nesting too deep", false;
        ws();
        if (p >= end)
            return err = "unexpected end of input", false;
        char c = *p;
        if (c == '"') {
            std::string s;
            if (!parseStr(s))
                return false;
            out.v = std::move(s);
            return true;
        }
        if (c == '{') {
            ++p;
            JsonVal::Obj obj;
            ws();
            if (p < end && *p == '}') {
                ++p;
                out.v = std::move(obj);
                return true;
            }
            while (p < end) {
                ws();
                std::string k;
                if (!parseStr(k))
                    return false;
                ws();
                if (p >= end || *p != ':')
                    return err = "expected ':'", false;
                ++p;
                JsonVal val;
                if (!parseVal(val, depth + 1))
                    return false;
                obj[std::move(k)] = std::move(val);
                ws();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == '}') {
                    ++p;
                    out.v = std::move(obj);
                    return true;
                }
                return err = "expected ',' or '}'", false;
            }
            return err = "unterminated object", false;
        }
        if (c == '[') {
            ++p;
            JsonVal::Arr arr;
            ws();
            if (p < end && *p == ']') {
                ++p;
                out.v = std::move(arr);
                return true;
            }
            while (p < end) {
                JsonVal val;
                if (!parseVal(val, depth + 1))
                    return false;
                arr.push_back(std::move(val));
                ws();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == ']') {
                    ++p;
                    out.v = std::move(arr);
                    return true;
                }
                return err = "expected ',' or ']'", false;
            }
            return err = "unterminated array", false;
        }
        if (c == 't' && end - p >= 4 && std::string_view(p, 4) == "true") {
            p += 4;
            out.v = true;
            return true;
        }
        if (c == 'f' && end - p >= 5 && std::string_view(p, 5) == "false") {
            p += 5;
            out.v = false;
            return true;
        }
        if (c == 'n' && end - p >= 4 && std::string_view(p, 4) == "null") {
            p += 4;
            out.v = nullptr;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char *start = p;
            if (*p == '-')
                ++p;
            while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
                ++p;
            if (p < end && *p == '.') {
                ++p;
                while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
                    ++p;
            }
            if (p < end && (*p == 'e' || *p == 'E')) {
                ++p;
                if (p < end && (*p == '+' || *p == '-'))
                    ++p;
                while (p < end && std::isdigit(static_cast<unsigned char>(*p)))
                    ++p;
            }
            std::string num(start, p);
            char *ep = nullptr;
            double d = std::strtod(num.c_str(), &ep);
            if (!ep || ep != num.c_str() + num.size() || !std::isfinite(d))
                return err = "invalid number", false;
            out.v = d;
            return true;
        }
        return err = "unexpected character", false;
    }
};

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

std::optional<Vec3> parseVec3(const JsonVal *j) {
    if (!j || !j->isArr() || j->asArr().size() < 3)
        return std::nullopt;
    const auto &a = j->asArr();
    return Vec3{a[0].asNum(1.0), a[1].asNum(1.0), a[2].asNum(1.0)};
}

UiTheme resolveThemePreset(std::string_view name) {
    const std::string low = toLowerCopy(name);
    if (low == "light") return UiTheme::light();
    if (low == "minimal") return UiTheme::minimal();
    if (low == "highcontrast") return UiTheme::highContrast();
    return UiTheme::darkGlass();
}

bool parseNode(const JsonVal &j, UiNode &out, std::size_t &totalNodes, int depth, std::string &err) {
    if (!j.isObj())
        return err = "node must be an object", false;
    if (depth > kMaxUiDepth)
        return err = "UI node tree exceeds max depth (64)", false;
    if (++totalNodes > kMaxUiNodes)
        return err = "UI document exceeds max node budget (8192)", false;

    const JsonVal *typeJ = j.get("type");
    if (!typeJ || !typeJ->isStr() || !parseNodeType(typeJ->asStr(), out.type))
        return err = "invalid or missing UI node type", false;

    if (const auto *v = j.get("id"); v && v->isStr()) out.id = v->asStr();
    if (const auto *v = j.get("title"); v && v->isStr()) out.title = v->asStr();
    if (const auto *v = j.get("label"); v && v->isStr()) out.label = v->asStr();
    if (const auto *v = j.get("text"); v && v->isStr()) out.text = v->asStr();
    if (const auto *v = j.get("placeholder"); v && v->isStr()) out.placeholder = v->asStr();
    if (const auto *v = j.get("tooltip"); v && v->isStr()) out.tooltip = v->asStr();
    if (const auto *v = j.get("font"); v && v->isStr()) out.fontRef = v->asStr();
    if (const auto *v = j.get("texture"); v && v->isStr()) out.textureRef = v->asStr();
    if (const auto *v = j.get("format"); v && v->isStr()) out.format = v->asStr();

    if (const auto *v = j.get("anchor"); v && v->isStr())
        out.anchor = parseAnchor(v->asStr());
    if (const auto *v = j.get("mode"); v && v->isStr()) {
        std::string low = toLowerCopy(v->asStr());
        if (low == "passive") out.panelMode = UiPanelMode::Passive;
        else if (low == "frameless" || low == "framelesspassive")
            out.panelMode = UiPanelMode::FramelessPassive;
        else out.panelMode = UiPanelMode::Interactive;
    } else if (out.anchor && *out.anchor == UiAnchor::Stretch && out.title.empty()) {
        out.panelMode = UiPanelMode::FramelessPassive;
    }

    if (const auto *v = j.get("x")) out.x = float(v->asNum(0.0));
    if (const auto *v = j.get("y")) out.y = float(v->asNum(0.0));
    if (const auto *v = j.get("w")) out.w = float(v->asNum(0.0));
    if (const auto *v = j.get("h")) out.h = float(v->asNum(0.0));
    if (const auto *v = j.get("offsetX")) out.offsetX = float(v->asNum(0.0));
    if (const auto *v = j.get("offsetY")) out.offsetY = float(v->asNum(0.0));
    if (const auto *v = j.get("gap")) out.gap = float(v->asNum(-1.0));
    if (const auto *v = j.get("padding")) out.padding = float(v->asNum(0.0));
    if (const auto *v = j.get("columns")) out.columns = std::max(1, int(v->asNum(2.0)));
    if (const auto *v = j.get("equalWidth")) out.equalWidth = v->asBool(false);
    if (const auto *v = j.get("dimBackdrop")) out.dimBackdrop = v->asBool(true);
    if (const auto *v = j.get("scrollable")) out.scrollable = v->asBool(false);

    out.color = parseVec3(j.get("color"));
    out.textColor = parseVec3(j.get("textColor"));
    out.accent = parseVec3(j.get("accent"));
    if (const auto *v = j.get("panelAlpha"); v && v->isNum()) out.panelAlpha = float(v->asNum(0.88));
    if (const auto *v = j.get("cornerRadius"); v && v->isNum()) out.cornerRadius = float(v->asNum(6.0));
    if (const auto *v = j.get("radius")) out.radius = float(v->asNum(0.0));
    if (const auto *v = j.get("scale")) out.scale = float(v->asNum(0.0));
    if (const auto *v = j.get("muted")) out.muted = v->asBool(false);
    if (const auto *v = j.get("highlighted")) out.highlighted = v->asBool(false);
    if (const auto *v = j.get("visible")) out.visible = v->asBool(true);

    if (const auto *v = j.get("value")) {
        if (v->isNum()) {
            out.floatValue = float(v->asNum(0.0));
            out.intValue = int(v->asNum(0.0));
        } else if (v->isBool()) {
            out.boolValue = v->asBool(false);
        } else if (v->isStr()) {
            out.text = v->asStr();
        }
    }
    if (const auto *v = j.get("min")) out.minValue = float(v->asNum(0.0));
    if (const auto *v = j.get("max")) out.maxValue = float(v->asNum(1.0));
    if (const auto *v = j.get("step")) out.step = float(v->asNum(0.0));
    if (const auto *v = j.get("maxLength"))
        out.maxLength = std::clamp<std::size_t>(std::size_t(v->asNum(64.0)), 1u, 1024u);

    if (const auto *v = j.get("options"); v && v->isArr()) {
        for (const auto &el : v->asArr()) {
            if (el.isStr())
                out.options.push_back(el.asStr());
        }
    }

    if (const auto *v = j.get("bindVisible"); v && v->isStr()) out.bindVisible = v->asStr();
    if (const auto *v = j.get("bindText"); v && v->isStr()) out.bindText = v->asStr();
    if (const auto *v = j.get("bindFloat"); v && v->isStr()) out.bindFloat = v->asStr();
    if (const auto *v = j.get("bindBool"); v && v->isStr()) out.bindBool = v->asStr();
    if (const auto *v = j.get("bindInt"); v && v->isStr()) out.bindInt = v->asStr();
    if (const auto *v = j.get("bindString"); v && v->isStr()) out.bindString = v->asStr();

    if (const auto *ch = j.get("children"); ch && ch->isArr()) {
        out.children.reserve(ch->asArr().size());
        for (const auto &cj : ch->asArr()) {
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

    JsonParser parser{json.data(), json.data() + json.size(), {}};
    JsonVal root;
    if (!parser.parseVal(root)) {
        res.error = "JSON parse error: " + parser.err;
        return res;
    }
    parser.ws();
    if (parser.p != parser.end) {
        res.error = "Trailing characters after JSON root";
        return res;
    }
    if (!root.isObj()) {
        res.error = "UI JSON root must be an object";
        return res;
    }

    auto doc = std::make_unique<UiDocument>();
    if (const auto *v = root.get("version"))
        doc->version = int(v->asNum(1.0));
    if (const auto *v = root.get("theme"); v && v->isStr())
        doc->themeName = v->asStr();

    if (const auto *fontsJ = root.get("fonts"); fontsJ && fontsJ->isObj()) {
        for (const auto &[name, fv] : fontsJ->asObj()) {
            UiFontDecl decl;
            if (fv.isStr()) {
                decl.path = fv.asStr();
            } else if (fv.isObj()) {
                if (const auto *pv = fv.get("path"); pv && pv->isStr())
                    decl.path = pv->asStr();
                if (const auto *sv = fv.get("size"))
                    decl.size = float(sv->asNum(20.0));
            }
            if (!isSafeRelativeAssetPath(decl.path)) {
                res.error = "Unsafe or invalid font asset path: " + decl.path;
                return res;
            }
            doc->fontDecls[name] = std::move(decl);
        }
    }

    if (const auto *texJ = root.get("textures"); texJ && texJ->isObj()) {
        for (const auto &[name, tv] : texJ->asObj()) {
            if (!tv.isStr() || !isSafeRelativeAssetPath(tv.asStr())) {
                res.error = "Unsafe or invalid texture asset path for key: " + name;
                return res;
            }
            doc->textureDecls[name] = tv.asStr();
        }
    }

    std::size_t totalNodes = 0;
    if (const auto *nodesJ = root.get("nodes"); nodesJ && nodesJ->isArr()) {
        for (const auto &nj : nodesJ->asArr()) {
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
    const std::string nodeKey =
        node.id.empty() ? (std::string(nodeTypeName(node.type)) + "_" + std::to_string(siblingIndex))
                        : node.id;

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
            themed.accentDark = *node.accent * 0.65;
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
        ui.pushId(nodeKey);
        if (ui.slider(node.label, v, node.minValue, node.maxValue,
                      node.format.empty() ? "%.2f" : node.format.c_str(), node.step))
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
