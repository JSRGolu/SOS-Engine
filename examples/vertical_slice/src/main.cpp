#include "Behaviors.hpp"
#include "VerticalSliceScene.hpp"
#include "assets/AssetPaths.hpp"
#include "game/GameHost.hpp"
#include "scene/SceneManager.hpp"
#include <iostream>
#include <memory>
#include <string>

int main(int argc, char **argv) {
    try {
        vertical_slice::registerVerticalSliceBehaviors();

        bool smokeTest = false;
        bool generateScene = false;
        std::string assetsDirOverride;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--smoke-test") {
                smokeTest = true;
            } else if (arg == "--generate-scene") {
                generateScene = true;
            } else if (arg == "--assets" && i + 1 < argc) {
                assetsDirOverride = argv[++i];
            }
        }

        const std::string exePath = (argc > 0 && argv && argv[0]) ? argv[0] : "";
        const std::string assetRoot =
            assetsDirOverride.empty()
                ? vertical_slice::resolveVerticalSliceAssetsDir(exePath)
                : assetsDirOverride;

        if (generateScene) {
            struct AuthorScene final : sos::Scene {
                void build() override {}
            } sc;
            if (!vertical_slice::buildVerticalSliceAuthoringScene(sc, assetRoot, true)) {
                std::cerr << "Failed to generate vertical-slice scene assets under: " << assetRoot
                          << "\n";
                return 1;
            }
            std::cout << "Generated terrain, navmesh, and Scenes/Main.sos.json in " << assetRoot
                      << "\n";
            return 0;
        }

        sos::SceneManager scenes;
        scenes.add("OutpostDawn", [assetRoot]() {
            return std::make_unique<vertical_slice::VerticalSliceScene>(assetRoot);
        });

        sos::GraphicsSettings gs;
        gs.windowTitle = "SOS Engine v2 — Outpost Dawn (Vertical Slice)";
        gs.width = 1280;
        gs.height = 720;
        gs.vsync = true;
        gs.antialiasing = sos::Antialiasing::Fxaa;
        gs.settingsMenu = true;

        sos::GameHost host(gs, exePath);
        return host.run(scenes, smokeTest);
    } catch (const std::exception &ex) {
        std::cerr << "VerticalSliceGame fatal: " << ex.what() << "\n";
        return 1;
    }
}
