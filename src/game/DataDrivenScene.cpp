#include "game/DataDrivenScene.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "scene/JsonHelpers.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>

namespace sos {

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
    nlohmann::json scenesJson = nlohmann::json::array();
    for (const auto &s : m.scenes)
        scenesJson.push_back({{"name", s.name}, {"path", s.path}});

    nlohmann::json doc = {
        {"title", m.title},
        {"version", m.version},
        {"startupScene", m.startupScene},
        {"uiHudPath", m.uiHudPath},
        {"width", m.width},
        {"height", m.height},
        {"fullscreen", m.fullscreen},
        {"vsync", m.vsync},
        {"antialiasing", int(m.antialiasing)},
        {"enableHostHotkeys", m.enableHostHotkeys},
        {"showHostBar", m.showHostBar},
        {"scenes", std::move(scenesJson)},
    };
    return saveJsonFile(path, doc);
}

GameManifestResult loadGameManifest(const std::filesystem::path &path) {
    nlohmann::json doc;
    std::string err;
    if (!loadJsonFile(path, doc, &err))
        return {false, {}, err};
    if (!doc.is_object())
        return {false, {}, "Invalid game.sos.json root"};

    try {
        GameManifest m;
        m.title = doc.value("title", m.title);
        m.version = doc.value("version", m.version);
        m.startupScene = doc.value("startupScene", m.startupScene);
        m.uiHudPath = doc.value("uiHudPath", m.uiHudPath);
        m.width = unsigned(std::clamp(doc.value("width", int(m.width)), 320, 7680));
        m.height = unsigned(std::clamp(doc.value("height", int(m.height)), 240, 4320));
        m.fullscreen = doc.value("fullscreen", m.fullscreen);
        m.vsync = doc.value("vsync", m.vsync);
        m.antialiasing =
            Antialiasing(std::clamp(doc.value("antialiasing", int(m.antialiasing)), 0, 3));
        m.enableHostHotkeys = doc.value("enableHostHotkeys", m.enableHostHotkeys);
        m.showHostBar = doc.value("showHostBar", m.showHostBar);

        if (doc.contains("scenes")) {
            if (!doc["scenes"].is_array())
                return {false, {}, "Malformed manifest: 'scenes' must be an array"};
            for (const auto &item : doc["scenes"]) {
                if (!item.is_object())
                    continue;
                GameSceneEntry entry;
                entry.name = item.value("name", std::string{});
                entry.path = item.value("path", std::string{});
                if (!entry.path.empty()) {
                    if (entry.name.empty())
                        entry.name = AssetPaths::utf8ToPath(entry.path).stem().string();
                    m.scenes.push_back(std::move(entry));
                }
            }
        }

        if (m.scenes.empty() && !m.startupScene.empty()) {
            std::string nm = AssetPaths::utf8ToPath(m.startupScene).stem().string();
            if (nm.size() > 4 && nm.substr(nm.size() - 4) == ".sos")
                nm.resize(nm.size() - 4);
            m.scenes.push_back({nm.empty() ? "Main" : nm, m.startupScene});
        }
        return {true, std::move(m), {}};
    } catch (const nlohmann::json::exception &e) {
        return {false, {}, std::string("Malformed manifest: ") + e.what()};
    }
}

DataDrivenScene::DataDrivenScene(std::string scenePath, std::string assetRoot,
                                 std::string uiHudPath)
    : scenePath_(std::move(scenePath)), assetRoot_(std::move(assetRoot)),
      uiHudPath_(std::move(uiHudPath)) {}

void DataDrivenScene::build() {
    loaded_ = false;
    lastError_.clear();
    hudDoc_.reset();

    if (scenePath_.find('\0') != std::string::npos) {
        lastError_ = "Invalid scene path containing NUL byte";
        SOS_LOG_ERROR("DataDrivenScene: " + lastError_);
        return;
    }

    std::filesystem::path fullScene;
    if (!assetRoot_.empty()) {
        auto resolved =
            AssetPaths::resolveWithin(AssetPaths::utf8ToPath(assetRoot_), scenePath_);
        if (!resolved) {
            lastError_ = "Unsafe scene path rejected outside assetRoot: " + scenePath_;
            SOS_LOG_ERROR("DataDrivenScene: " + lastError_);
            return;
        }
        fullScene = *resolved;
    } else {
        fullScene = AssetPaths::utf8ToPath(scenePath_);
    }

    SceneSerializeOptions opt;
    opt.assetRoot = assetRoot_;
    opt.assets = &assetCache_;
    opt.preserveIds = true;

    auto res = SceneSerializer::loadFile(AssetPaths::pathToUtf8(fullScene), *this, true, opt);
    if (!res.ok) {
        lastError_ = res.error;
        SOS_LOG_ERROR("DataDrivenScene: failed to load scene '" + scenePath_ + "': " + res.error);
        return;
    }
    loaded_ = true;

    if (!uiHudPath_.empty()) {
        std::filesystem::path fullUi;
        if (!assetRoot_.empty()) {
            auto resolvedUi =
                AssetPaths::resolveWithin(AssetPaths::utf8ToPath(assetRoot_), uiHudPath_);
            if (!resolvedUi) {
                SOS_LOG_WARN("DataDrivenScene: rejected unsafe HUD path outside assetRoot: " +
                             uiHudPath_);
                return;
            }
            fullUi = *resolvedUi;
        } else {
            fullUi = AssetPaths::utf8ToPath(uiHudPath_);
        }
        auto uiRes = UiDocument::loadFile(fullUi, &assetCache_);
        if (uiRes) {
            hudDoc_ = std::move(uiRes.document);
            uiBindings_.onClick("quit", [this]() { requestQuit(); });
            uiBindings_.onClick("exit", [this]() { requestQuit(); });
        } else {
            SOS_LOG_WARN("DataDrivenScene: failed to load HUD '" + uiHudPath_ + "': " +
                         uiRes.error);
        }
    }
}

void DataDrivenScene::drawUi(UiContext &ui) {
    if (hudDoc_)
        hudDoc_->draw(ui, uiBindings_);
}

} // namespace sos
