#include "assets/AssetPaths.hpp"
#include "game/DataDrivenScene.hpp"
#include "game/GameHost.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

std::string normalizeRel(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

std::string deriveSceneName(const std::string &path) {
    std::string nm = sos::AssetPaths::utf8ToPath(path).stem().string();
    if (nm.size() > 4 && nm.substr(nm.size() - 4) == ".sos")
        nm.resize(nm.size() - 4);
    return nm.empty() ? "Main" : nm;
}

} // namespace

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

        std::vector<sos::GameSceneEntry> orderedScenes;
        orderedScenes.reserve(m.scenes.size() + 1);
        std::optional<std::size_t> startupIdx;
        const std::string startupNorm = normalizeRel(m.startupScene);
        if (!startupNorm.empty()) {
            for (std::size_t i = 0; i < m.scenes.size(); ++i) {
                if (normalizeRel(m.scenes[i].path) == startupNorm ||
                    m.scenes[i].name == m.startupScene) {
                    startupIdx = i;
                    break;
                }
            }
            if (startupIdx) {
                orderedScenes.push_back(m.scenes[*startupIdx]);
            } else {
                orderedScenes.push_back({deriveSceneName(m.startupScene), m.startupScene});
            }
        }
        for (std::size_t i = 0; i < m.scenes.size(); ++i) {
            if (startupIdx && i == *startupIdx)
                continue;
            orderedScenes.push_back(m.scenes[i]);
        }

        sos::SceneManager scenes;
        for (const auto &entry : orderedScenes) {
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

        sos::GameHost host(m.toGraphicsSettings(), argc > 0 && argv && argv[0] ? argv[0] : "");
        return host.run(scenes, smokeTest);
    } catch (const std::exception &ex) {
        std::cerr << "SosRuntime fatal: " << ex.what() << "\n";
        return 1;
    }
}
