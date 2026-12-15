#include "assets/AssetPaths.hpp"
#include "game/DataDrivenScene.hpp"
#include "game/GameHost.hpp"
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char **argv) {
    try {
        std::filesystem::path manifestPath;
        bool smokeTest = false;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--smoke-test") {
                smokeTest = true;
            } else if (arg == "--manifest" && i + 1 < argc) {
                manifestPath = sos::AssetPaths::utf8ToPath(argv[++i]);
            }
        }

        if (manifestPath.empty()) {
            auto root = sos::AssetPaths::resourceRoot(argc > 0 ? argv[0] : nullptr);
            manifestPath = root / "game.sos.json";
        }

        auto loaded = sos::loadGameManifest(manifestPath);
        if (!loaded) {
            std::cerr << "SosRuntime error: " << loaded.error << "\n";
            return 1;
        }

        const auto &m = loaded.manifest;
        std::string assetRoot =
            sos::AssetPaths::pathToUtf8(manifestPath.has_parent_path() ? manifestPath.parent_path()
                                                                       : std::filesystem::current_path());

        sos::SceneManager scenes;
        for (const auto &entry : m.scenes) {
            std::string scPath = entry.path;
            std::string uiPath = m.uiHudPath;
            scenes.add(entry.name, [scPath, assetRoot, uiPath]() {
                return std::make_unique<sos::DataDrivenScene>(scPath, assetRoot, uiPath);
            });
        }

        if (scenes.count() == 0) {
            std::cerr << "SosRuntime error: manifest lists no scenes.\n";
            return 1;
        }

        sos::GameHost host(m.toGraphicsSettings());
        return host.run(scenes, smokeTest);
    } catch (const std::exception &ex) {
        std::cerr << "SosRuntime fatal: " << ex.what() << "\n";
        return 1;
    }
}
