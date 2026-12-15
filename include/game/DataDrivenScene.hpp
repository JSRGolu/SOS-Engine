#pragma once
#include "assets/AssetCache.hpp"
#include "game/UiDocument.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/Scene.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sos {

struct GameSceneEntry {
    std::string name;
    std::string path; // Relative to manifest root (e.g. "Scenes/Main.sos.json")
};

/// Standalone game manifest (`game.sos.json`) read by SosRuntime and written by ProjectExporter.
struct GameManifest {
    std::string title = "SOS Game";
    std::string version = "1.0.0";
    std::string startupScene = "Scenes/Main.sos.json";
    std::vector<GameSceneEntry> scenes;
    std::string uiHudPath; // Optional .ui.json HUD overlay
    unsigned width = 1280;
    unsigned height = 720;
    bool fullscreen = false;
    bool vsync = true;
    Antialiasing antialiasing = Antialiasing::Fxaa;
    bool enableHostHotkeys = false;
    bool showHostBar = false;

    GraphicsSettings toGraphicsSettings() const;
};

struct GameManifestResult {
    bool ok = false;
    GameManifest manifest;
    std::string error;
    explicit operator bool() const { return ok; }
};

GameManifestResult loadGameManifest(const std::filesystem::path &path);
bool saveGameManifest(const std::filesystem::path &path, const GameManifest &manifest);

/// Headless-testable data-driven Scene that boots a `.sos.json` scene and optional `.ui.json` HUD.
class DataDrivenScene : public Scene {
    std::string scenePath_;
    std::string assetRoot_;
    std::string uiHudPath_;
    AssetCache assetCache_;
    std::unique_ptr<UiDocument> hudDoc_;
    UiBindings uiBindings_;
    bool loaded_ = false;
    std::string lastError_;

  public:
    DataDrivenScene(std::string scenePath, std::string assetRoot, std::string uiHudPath = {});

    void build() override;
    void drawUi(UiContext &ui) override;

    bool isLoaded() const { return loaded_; }
    const std::string &lastError() const { return lastError_; }
    const std::string &scenePath() const { return scenePath_; }
};

} // namespace sos
