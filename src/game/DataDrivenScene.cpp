#include "game/DataDrivenScene.hpp"
#include "assets/AssetPaths.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace sos {
namespace {

std::string escapeJson(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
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
    return out;
}

// Lightweight self-contained JSON reader for game.sos.json (pure SosCore, zero dependencies).
struct MiniJson {
    std::string_view src;
    std::size_t pos = 0;

    void skipWs() {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos])))
            ++pos;
    }
    bool consume(char c) {
        skipWs();
        if (pos < src.size() && src[pos] == c) {
            ++pos;
            return true;
        }
        return false;
    }
    bool parseString(std::string &out) {
        skipWs();
        if (pos >= src.size() || src[pos] != '"')
            return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"')
                return true;
            if (c == '\\' && pos < src.size()) {
                char e = src[pos++];
                if (e == 'n') out.push_back('\n');
                else if (e == 'r') out.push_back('\r');
                else if (e == 't') out.push_back('\t');
                else out.push_back(e);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseBool(bool &out) {
        skipWs();
        if (src.substr(pos, 4) == "true") {
            pos += 4;
            out = true;
            return true;
        }
        if (src.substr(pos, 5) == "false") {
            pos += 5;
            out = false;
            return true;
        }
        return false;
    }
    bool parseInt(int &out) {
        skipWs();
        std::size_t start = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+'))
            ++pos;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos])))
            ++pos;
        if (pos == start)
            return false;
        try {
            out = std::stoi(std::string(src.substr(start, pos - start)));
            return true;
        } catch (...) {
            return false;
        }
    }
    bool skipValue() {
        skipWs();
        if (pos >= src.size())
            return false;
        char c = src[pos];
        if (c == '"') {
            std::string dummy;
            return parseString(dummy);
        }
        if (c == '{') {
            ++pos;
            if (consume('}'))
                return true;
            while (true) {
                std::string k;
                if (!parseString(k) || !consume(':') || !skipValue())
                    return false;
                if (consume('}'))
                    return true;
                if (!consume(','))
                    return false;
            }
        }
        if (c == '[') {
            ++pos;
            if (consume(']'))
                return true;
            while (true) {
                if (!skipValue())
                    return false;
                if (consume(']'))
                    return true;
                if (!consume(','))
                    return false;
            }
        }
        while (pos < src.size() && src[pos] != ',' && src[pos] != '}' && src[pos] != ']' &&
               !std::isspace(static_cast<unsigned char>(src[pos])))
            ++pos;
        return true;
    }
};

} // namespace

GraphicsSettings GameManifest::toGraphicsSettings() const {
    GraphicsSettings gs;
    gs.windowTitle = title.empty() ? "SOS Game" : title;
    gs.width = std::clamp(width, 320u, 7680u);
    gs.height = std::clamp(height, 240u, 4320u);
    gs.mode = fullscreen ? WindowMode::Fullscreen : WindowMode::Windowed;
    gs.vsync = vsync;
    gs.antialiasing = antialiasing;
    gs.enableHostHotkeys = enableHostHotkeys;
    gs.showHostBar = showHostBar;
    gs.settingsMenu = true;
    return gs;
}

bool saveGameManifest(const std::filesystem::path &path, const GameManifest &m) {
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << "{\n";
    out << "  \"title\": \"" << escapeJson(m.title) << "\",\n";
    out << "  \"version\": \"" << escapeJson(m.version) << "\",\n";
    out << "  \"startupScene\": \"" << escapeJson(m.startupScene) << "\",\n";
    out << "  \"uiHudPath\": \"" << escapeJson(m.uiHudPath) << "\",\n";
    out << "  \"width\": " << m.width << ",\n";
    out << "  \"height\": " << m.height << ",\n";
    out << "  \"fullscreen\": " << (m.fullscreen ? "true" : "false") << ",\n";
    out << "  \"vsync\": " << (m.vsync ? "true" : "false") << ",\n";
    out << "  \"antialiasing\": " << int(m.antialiasing) << ",\n";
    out << "  \"enableHostHotkeys\": " << (m.enableHostHotkeys ? "true" : "false") << ",\n";
    out << "  \"showHostBar\": " << (m.showHostBar ? "true" : "false") << ",\n";
    out << "  \"scenes\": [\n";
    for (std::size_t i = 0; i < m.scenes.size(); ++i) {
        out << "    {\"name\": \"" << escapeJson(m.scenes[i].name) << "\", \"path\": \""
            << escapeJson(m.scenes[i].path) << "\"}";
        if (i + 1 < m.scenes.size())
            out << ",";
        out << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return out.good();
}

GameManifestResult loadGameManifest(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {false, {}, "Cannot open manifest: " + AssetPaths::pathToUtf8(path)};
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }

    MiniJson p{text, 0};
    if (!p.consume('{'))
        return {false, {}, "Invalid game.sos.json root"};

    GameManifest m;
    if (!p.consume('}')) {
        while (true) {
            std::string key;
            if (!p.parseString(key) || !p.consume(':'))
                return {false, {}, "Malformed game.sos.json key/value"};
            if (key == "title") {
                if (!p.parseString(m.title)) return {false, {}, "Invalid title"};
            } else if (key == "version") {
                if (!p.parseString(m.version)) return {false, {}, "Invalid version"};
            } else if (key == "startupScene") {
                if (!p.parseString(m.startupScene)) return {false, {}, "Invalid startupScene"};
            } else if (key == "uiHudPath") {
                if (!p.parseString(m.uiHudPath)) return {false, {}, "Invalid uiHudPath"};
            } else if (key == "width") {
                int v = 1280;
                if (!p.parseInt(v)) return {false, {}, "Invalid width"};
                m.width = unsigned(std::clamp(v, 320, 7680));
            } else if (key == "height") {
                int v = 720;
                if (!p.parseInt(v)) return {false, {}, "Invalid height"};
                m.height = unsigned(std::clamp(v, 240, 4320));
            } else if (key == "fullscreen") {
                if (!p.parseBool(m.fullscreen)) return {false, {}, "Invalid fullscreen"};
            } else if (key == "vsync") {
                if (!p.parseBool(m.vsync)) return {false, {}, "Invalid vsync"};
            } else if (key == "antialiasing") {
                int v = 3;
                if (!p.parseInt(v)) return {false, {}, "Invalid antialiasing"};
                m.antialiasing = Antialiasing(std::clamp(v, 0, 3));
            } else if (key == "enableHostHotkeys") {
                if (!p.parseBool(m.enableHostHotkeys)) return {false, {}, "Invalid enableHostHotkeys"};
            } else if (key == "showHostBar") {
                if (!p.parseBool(m.showHostBar)) return {false, {}, "Invalid showHostBar"};
            } else if (key == "scenes") {
                if (!p.consume('[')) return {false, {}, "Invalid scenes array"};
                if (!p.consume(']')) {
                    while (true) {
                        if (!p.consume('{')) return {false, {}, "Invalid scene entry"};
                        GameSceneEntry entry;
                        if (!p.consume('}')) {
                            while (true) {
                                std::string ek;
                                if (!p.parseString(ek) || !p.consume(':'))
                                    return {false, {}, "Invalid scene entry key"};
                                if (ek == "name") p.parseString(entry.name);
                                else if (ek == "path") p.parseString(entry.path);
                                else p.skipValue();
                                if (p.consume('}')) break;
                                if (!p.consume(',')) return {false, {}, "Expected comma in scene entry"};
                            }
                        }
                        if (!entry.path.empty()) {
                            if (entry.name.empty())
                                entry.name = AssetPaths::utf8ToPath(entry.path).stem().string();
                            m.scenes.push_back(std::move(entry));
                        }
                        if (p.consume(']')) break;
                        if (!p.consume(',')) return {false, {}, "Expected comma in scenes array"};
                    }
                }
            } else {
                if (!p.skipValue())
                    return {false, {}, "Failed to skip unknown field: " + key};
            }
            if (p.consume('}'))
                break;
            if (!p.consume(','))
                return {false, {}, "Expected comma in game.sos.json"};
        }
    }

    if (m.scenes.empty() && !m.startupScene.empty()) {
        std::string nm = AssetPaths::utf8ToPath(m.startupScene).stem().string();
        if (nm.size() > 4 && nm.substr(nm.size() - 4) == ".sos")
            nm.resize(nm.size() - 4);
        m.scenes.push_back({nm.empty() ? "Main" : nm, m.startupScene});
    }
    return {true, std::move(m), {}};
}

DataDrivenScene::DataDrivenScene(std::string scenePath, std::string assetRoot,
                                 std::string uiHudPath)
    : scenePath_(std::move(scenePath)), assetRoot_(std::move(assetRoot)),
      uiHudPath_(std::move(uiHudPath)) {}

void DataDrivenScene::build() {
    loaded_ = false;
    lastError_.clear();
    hudDoc_.reset();

    std::filesystem::path fullScene = AssetPaths::utf8ToPath(scenePath_);
    if (fullScene.is_relative() && !assetRoot_.empty())
        fullScene = AssetPaths::utf8ToPath(assetRoot_) / fullScene;

    SceneSerializeOptions opt;
    opt.assetRoot = assetRoot_;
    opt.assets = &assetCache_;
    opt.preserveIds = true;

    auto res = SceneSerializer::loadFile(AssetPaths::pathToUtf8(fullScene), *this, true, opt);
    if (!res.ok) {
        lastError_ = res.error;
        return;
    }
    loaded_ = true;

    if (!uiHudPath_.empty()) {
        std::filesystem::path fullUi = AssetPaths::utf8ToPath(uiHudPath_);
        if (fullUi.is_relative() && !assetRoot_.empty())
            fullUi = AssetPaths::utf8ToPath(assetRoot_) / fullUi;
        auto uiRes = UiDocument::loadFile(fullUi, &assetCache_);
        if (uiRes) {
            hudDoc_ = std::move(uiRes.document);
            uiBindings_.onClick("quit", [this]() { requestQuit(); });
            uiBindings_.onClick("exit", [this]() { requestQuit(); });
        }
    }
}

void DataDrivenScene::drawUi(UiContext &ui) {
    if (hudDoc_)
        hudDoc_->draw(ui, uiBindings_);
}

} // namespace sos
