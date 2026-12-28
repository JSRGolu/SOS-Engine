#include "editor/ProjectExporter.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "game/DataDrivenScene.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>

namespace sos::editor {
namespace fs = std::filesystem;

namespace {

bool copyDirectoryTree(const fs::path &src, const fs::path &dst, std::size_t &copied) {
    std::error_code ec;
    if (!fs::exists(src, ec) || !fs::is_directory(src, ec))
        return true;
    fs::create_directories(dst, ec);
    if (ec)
        return false;
    for (auto it = fs::recursive_directory_iterator(src, fs::directory_options::skip_permission_denied,
                                                    ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const auto &p = it->path();
        auto rel = fs::relative(p, src, ec);
        if (ec)
            continue;
        auto target = dst / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (it->is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            if (fs::copy_file(p, target, fs::copy_options::overwrite_existing, ec))
                ++copied;
        }
    }
    return true;
}

std::string sceneStemName(const fs::path &p) {
    std::string s = p.filename().string();
    if (s.size() > 9 && s.substr(s.size() - 9) == ".sos.json")
        return s.substr(0, s.size() - 9);
    if (s.size() > 5 && s.substr(s.size() - 5) == ".json")
        return s.substr(0, s.size() - 5);
    return p.stem().string();
}

std::vector<GameSceneEntry> discoverScenes(const fs::path &packageRoot,
                                           const std::string &startupRel) {
    std::vector<GameSceneEntry> out;
    std::set<std::string> seenPaths;

    auto addUnique = [&](const std::string &rel) {
        if (rel.empty())
            return;
        std::string norm = rel;
        std::replace(norm.begin(), norm.end(), '\\', '/');
        if (!seenPaths.insert(norm).second)
            return;
        std::string nm = sceneStemName(AssetPaths::utf8ToPath(norm));
        if (nm.empty())
            nm = "Main";
        out.push_back({nm, norm});
    };

    addUnique(startupRel);

    std::error_code ec;
    fs::path scenesDir = packageRoot / "Scenes";
    if (fs::exists(scenesDir, ec) && fs::is_directory(scenesDir, ec)) {
        std::vector<std::string> found;
        for (auto it = fs::recursive_directory_iterator(scenesDir, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec))
                continue;
            std::string fn = it->path().filename().string();
            if (fn.size() > 9 && fn.substr(fn.size() - 9) == ".sos.json") {
                auto rel = fs::relative(it->path(), packageRoot, ec);
                if (!ec)
                    found.push_back(AssetPaths::pathToUtf8(rel));
            }
        }
        std::sort(found.begin(), found.end());
        for (const auto &r : found)
            addUnique(r);
    }
    return out;
}

} // namespace

std::string ProjectExporter::sanitizeFileName(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
            out.push_back(c);
        else if (c == ' ' && (out.empty() || out.back() != '_'))
            out.push_back('_');
    }
    if (out.empty())
        out = "SosGame";
    return out;
}

std::string ProjectExporter::locateRuntimeBinary(std::string_view editorExePath) {
#ifdef _WIN32
    const char *exeName = "SosRuntime.exe";
#else
    const char *exeName = "SosRuntime";
#endif
    std::error_code ec;
    std::vector<fs::path> candidates;
    if (!editorExePath.empty()) {
        fs::path ed = AssetPaths::utf8ToPath(editorExePath);
        if (ed.has_parent_path())
            candidates.push_back(ed.parent_path() / exeName);
    }
    candidates.push_back(fs::current_path() / exeName);
    candidates.push_back(fs::current_path() / "build" / "Release" / exeName);
    candidates.push_back(fs::current_path() / "build" / exeName);

    for (const auto &c : candidates) {
        if (fs::exists(c, ec) && fs::is_regular_file(c, ec))
            return AssetPaths::pathToUtf8(fs::weakly_canonical(c, ec));
    }
    return {};
}

ExportResult ProjectExporter::exportGame(const ProjectWorkspace &workspace,
                                         const ExportOptions &options, const Scene *activeScene,
                                         std::string_view activeSceneRelPath) {
    ExportResult res;
    if (options.outputDir.empty()) {
        res.error = "Output directory cannot be empty";
        return res;
    }

    const std::string safeName = sanitizeFileName(options.gameTitle);
    fs::path baseOut = AssetPaths::utf8ToPath(options.outputDir);
    fs::path pkgRoot =
        baseOut / (options.mode == ExportMode::CppCMakeProject ? (safeName + "_Cpp") : safeName);

    std::error_code ec;
    fs::create_directories(pkgRoot, ec);
    if (ec) {
        res.error = "Failed to create export folder: " + AssetPaths::pathToUtf8(pkgRoot);
        return res;
    }

    // 1. Copy workspace content folders (standard TitleCase and lowercase asset trees)
    static constexpr const char *kContentDirs[] = {
        "Assets", "Scenes", "Prefabs", "UI", "Scripts",
        "assets", "scenes", "prefabs", "ui", "scripts",
        "terrain", "models", "audio", "nav", "textures"};
    if (workspace.isOpen()) {
        fs::path wsRoot = AssetPaths::utf8ToPath(workspace.rootDir());
        for (const char *d : kContentDirs) {
            copyDirectoryTree(wsRoot / d, pkgRoot / d, res.filesCopied);
        }
    }

    // 2. Ensure startup scene exists in package (save activeScene if provided and startup missing or matches)
    std::string startupRel =
        options.startupScene.empty() ? "Scenes/Main.sos.json" : options.startupScene;
    std::replace(startupRel.begin(), startupRel.end(), '\\', '/');
    fs::path startupFull = pkgRoot / AssetPaths::utf8ToPath(startupRel);
    if (activeScene && (!fs::exists(startupFull, ec) ||
                        (!activeSceneRelPath.empty() && activeSceneRelPath == startupRel))) {
        fs::create_directories(startupFull.parent_path(), ec);
        const std::string relRoot =
            workspace.isOpen() ? workspace.rootDir() : AssetPaths::pathToUtf8(pkgRoot);
        const std::string sceneJson = SceneSerializer::serialize(*activeScene, relRoot);
        {
            std::ofstream sf(startupFull, std::ios::binary | std::ios::trunc);
            if (sf) {
                sf.write(sceneJson.data(), std::streamsize(sceneJson.size()));
                if (sf.good())
                    ++res.filesCopied;
            }
        }
        // Persist any in-memory terrain binaries into pkgRoot cleanly without mutating workspace.
        for (const auto &e : activeScene->entities()) {
            const auto *tc = e.tryGet<TerrainComponent>();
            if (!tc || !tc->asset || !tc->asset->valid())
                continue;
            std::string binRel = tc->terrainPath.empty()
                                     ? ("terrain/terrain_" + std::to_string(e.id()) + ".sosterrain")
                                     : tc->terrainPath;
            std::replace(binRel.begin(), binRel.end(), '\\', '/');
            if (workspace.isOpen()) {
                fs::path wsRoot = AssetPaths::utf8ToPath(workspace.rootDir());
                fs::path srcBin = AssetPaths::utf8ToPath(binRel);
                std::error_code relEc;
                if (srcBin.is_absolute()) {
                    auto rel = fs::relative(srcBin, wsRoot, relEc);
                    if (!relEc && !rel.empty() && rel.native().find(fs::path::value_type('.')) != 0)
                        binRel = AssetPaths::pathToUtf8(rel);
                }
            }
            if (auto dstBin = AssetPaths::resolveWithin(pkgRoot, binRel);
                dstBin && !fs::exists(*dstBin, ec)) {
                fs::create_directories(dstBin->parent_path(), ec);
                if (tc->asset->saveBinary(AssetPaths::pathToUtf8(*dstBin)))
                    ++res.filesCopied;
            }
        }
    }

    // 3. Write game.sos.json manifest
    GameManifest manifest;
    manifest.title = options.gameTitle.empty() ? "SOS Game" : options.gameTitle;
    manifest.version = options.version.empty() ? "1.0.0" : options.version;
    manifest.startupScene = startupRel;
    manifest.uiHudPath = options.uiHudPath;
    manifest.width = options.width;
    manifest.height = options.height;
    manifest.fullscreen = options.fullscreen;
    manifest.vsync = options.vsync;
    manifest.antialiasing = options.antialiasing;
    manifest.enableHostHotkeys = false;
    manifest.showHostBar = false;
    manifest.scenes = discoverScenes(pkgRoot, startupRel);

    fs::path manifestFile = pkgRoot / "game.sos.json";
    if (!saveGameManifest(manifestFile, manifest)) {
        res.error = "Failed to write game.sos.json";
        return res;
    }
    ++res.filesCopied;

    res.outputPath = AssetPaths::pathToUtf8(pkgRoot);
    res.manifestPath = AssetPaths::pathToUtf8(manifestFile);

    if (options.mode == ExportMode::StandaloneApp) {
        std::string rtBin = options.runtimeBinaryPath.empty() ? locateRuntimeBinary()
                                                              : options.runtimeBinaryPath;
        if (!rtBin.empty() && fs::exists(AssetPaths::utf8ToPath(rtBin), ec)) {
#ifdef _WIN32
            std::string dstExeName = safeName + ".exe";
#else
            std::string dstExeName = safeName;
#endif
            fs::path dstExe = pkgRoot / dstExeName;
            if (!fs::copy_file(AssetPaths::utf8ToPath(rtBin), dstExe,
                               fs::copy_options::overwrite_existing, ec)) {
                res.error = "Failed to copy SosRuntime binary to " + AssetPaths::pathToUtf8(dstExe);
                return res;
            }
            ++res.filesCopied;
            res.executablePath = AssetPaths::pathToUtf8(dstExe);

            // Copy Filament .filamat shaders, Roboto font, and THIRD_PARTY_NOTICES.md
            fs::path rtDir = AssetPaths::utf8ToPath(rtBin).parent_path();
            fs::path resRoot = AssetPaths::resourceRoot();
            if (fs::exists(rtDir / "materials", ec))
                copyDirectoryTree(rtDir / "materials", pkgRoot / "materials", res.filesCopied);
            else if (fs::exists(resRoot / "materials", ec))
                copyDirectoryTree(resRoot / "materials", pkgRoot / "materials", res.filesCopied);

            if (fs::exists(rtDir / "assets" / "fonts", ec))
                copyDirectoryTree(rtDir / "assets" / "fonts", pkgRoot / "assets" / "fonts",
                                  res.filesCopied);
            else if (fs::exists(resRoot / "assets" / "fonts", ec))
                copyDirectoryTree(resRoot / "assets" / "fonts", pkgRoot / "assets" / "fonts",
                                  res.filesCopied);

            bool hasFilamat = false;
            if (fs::exists(pkgRoot / "materials", ec) && fs::is_directory(pkgRoot / "materials", ec)) {
                for (auto it = fs::directory_iterator(pkgRoot / "materials", ec);
                     !ec && it != fs::directory_iterator(); it.increment(ec)) {
                    if (it->is_regular_file(ec) && it->path().extension() == ".filamat") {
                        hasFilamat = true;
                        break;
                    }
                }
            }
            if (!hasFilamat) {
                SOS_LOG_WARN("StandaloneApp export: no compiled .filamat shaders found under materials/; ensure SosMaterials was built alongside SosRuntime.");
            }

            bool hasFonts = false;
            if (fs::exists(pkgRoot / "assets" / "fonts", ec) &&
                fs::is_directory(pkgRoot / "assets" / "fonts", ec)) {
                for (auto it = fs::directory_iterator(pkgRoot / "assets" / "fonts", ec);
                     !ec && it != fs::directory_iterator(); it.increment(ec)) {
                    if (it->is_regular_file(ec)) {
                        hasFonts = true;
                        break;
                    }
                }
            }
            if (!hasFonts) {
                SOS_LOG_WARN("StandaloneApp export: no font files copied under assets/fonts/.");
            }

            if (fs::exists(resRoot / "THIRD_PARTY_NOTICES.md", ec)) {
                fs::copy_file(resRoot / "THIRD_PARTY_NOTICES.md",
                              pkgRoot / "THIRD_PARTY_NOTICES.md",
                              fs::copy_options::overwrite_existing, ec);
                ++res.filesCopied;
            }
        } else if (options.requireRuntimeBinary) {
            res.error = "SosRuntime binary not found (build SosRuntime target first)";
            return res;
        } else {
            SOS_LOG_WARN("SosRuntime binary not found; StandaloneApp export contains assets and manifest only.");
        }
    } else {
        // Mode 2: Standalone C++20 CMake project
        fs::path srcDir = pkgRoot / "src";
        fs::create_directories(srcDir, ec);

        std::string corePath = options.engineCorePath;
        if (corePath.empty())
            corePath = "../SOS-Engine";
        std::replace(corePath.begin(), corePath.end(), '\\', '/');

        // CMakeLists.txt
        {
            std::ofstream cm(pkgRoot / "CMakeLists.txt", std::ios::binary | std::ios::trunc);
            cm << "cmake_minimum_required(VERSION 3.24)\n"
               << "project(" << safeName << " VERSION " << manifest.version << " LANGUAGES CXX)\n"
               << "set(CMAKE_CXX_STANDARD 20)\n"
               << "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
               << "set(CMAKE_CXX_EXTENSIONS OFF)\n\n"
               << "set(SOS_BUILD_TESTS OFF CACHE BOOL \"\" FORCE)\n"
               << "set(SOS_BUILD_EDITOR OFF CACHE BOOL \"\" FORCE)\n"
               << "set(SOS_BUILD_RUNTIME OFF CACHE BOOL \"\" FORCE)\n"
               << "set(SOS_BUILD_EXAMPLES OFF CACHE BOOL \"\" FORCE)\n"
               << "set(SOS_ENGINE_CORE_DIR \"" << corePath
               << "\" CACHE PATH \"Path to SOS-Engine\")\n"
               << "add_subdirectory(${SOS_ENGINE_CORE_DIR} sos_engine_build)\n\n"
               << "file(GLOB SOS_GAME_SCRIPT_SOURCES CONFIGURE_DEPENDS \"${CMAKE_CURRENT_SOURCE_DIR}/Scripts/*.cpp\")\n"
               << "add_executable(" << safeName << " src/main.cpp ${SOS_GAME_SCRIPT_SOURCES})\n"
               << "target_include_directories(" << safeName
               << " PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})\n"
               << "target_link_libraries(" << safeName << " PRIVATE SosEngineLib)\n"
               << "sos_deploy_runtime_assets(" << safeName << " \"${SOS_ALL_FILAMAT}\")\n"
               << "add_custom_command(TARGET " << safeName << " POST_BUILD\n"
               << "    COMMAND ${CMAKE_COMMAND} -E copy_if_different\n"
               << "        \"${CMAKE_CURRENT_SOURCE_DIR}/game.sos.json\"\n"
               << "        \"$<TARGET_FILE_DIR:" << safeName << ">/game.sos.json\"\n"
               << ")\n"
               << "foreach(_sos_dir Assets Scenes Prefabs UI Scripts assets scenes prefabs ui scripts terrain models audio nav textures)\n"
               << "    if(EXISTS \"${CMAKE_CURRENT_SOURCE_DIR}/${_sos_dir}\")\n"
               << "        add_custom_command(TARGET " << safeName << " POST_BUILD\n"
               << "            COMMAND ${CMAKE_COMMAND} -E copy_directory\n"
               << "                \"${CMAKE_CURRENT_SOURCE_DIR}/${_sos_dir}\"\n"
               << "                \"$<TARGET_FILE_DIR:" << safeName << ">/${_sos_dir}\"\n"
               << "        )\n"
               << "    endif()\n"
               << "endforeach()\n";
            ++res.filesCopied;
        }

        // src/CustomBehaviors.hpp (auto-includes Scripts/*.hpp from workspace)
        {
            std::ofstream bh(srcDir / "CustomBehaviors.hpp", std::ios::binary | std::ios::trunc);
            bh << "#pragma once\n"
               << "#include \"scene/BehaviorRegistry.hpp\"\n"
               << "#include \"scene/Entity.hpp\"\n"
               << "#include \"scene/Scene.hpp\"\n";
            fs::path scriptsDir = pkgRoot / "Scripts";
            if (fs::exists(scriptsDir, ec) && fs::is_directory(scriptsDir, ec)) {
                std::vector<std::string> scriptHeaders;
                for (auto it = fs::directory_iterator(scriptsDir, ec);
                     !ec && it != fs::directory_iterator(); it.increment(ec)) {
                    if (it->is_regular_file(ec) && it->path().extension() == ".hpp")
                        scriptHeaders.push_back(it->path().filename().string());
                }
                std::sort(scriptHeaders.begin(), scriptHeaders.end());
                for (const auto &h : scriptHeaders)
                    bh << "#include \"Scripts/" << h << "\"\n";
            }
            bh << "\ninline void registerCustomBehaviors() {\n"
               << "    auto &reg = sos::BehaviorRegistry::global();\n"
               << "    // Behaviors using SOS_REGISTER_BEHAVIOR(...) self-register automatically.\n"
               << "    (void)reg;\n"
               << "}\n";
            ++res.filesCopied;
        }

        // src/main.cpp
        {
            std::ofstream mn(srcDir / "main.cpp", std::ios::binary | std::ios::trunc);
            mn << "#include \"CustomBehaviors.hpp\"\n"
               << "#include \"assets/AssetPaths.hpp\"\n"
               << "#include \"game/DataDrivenScene.hpp\"\n"
               << "#include \"game/GameHost.hpp\"\n"
               << "#include <filesystem>\n"
               << "#include <iostream>\n\n"
               << "int main(int argc, char **argv) {\n"
               << "    registerCustomBehaviors();\n"
               << "    auto root = sos::AssetPaths::resourceRoot(argc > 0 && argv && argv[0] ? argv[0] : \"\");\n"
               << "    auto manifestPath = root / \"game.sos.json\";\n"
               << "    if (!std::filesystem::exists(manifestPath))\n"
               << "        manifestPath = std::filesystem::current_path() / \"game.sos.json\";\n"
               << "    auto loaded = sos::loadGameManifest(manifestPath);\n"
               << "    if (!loaded) {\n"
               << "        std::cerr << \"Manifest error: \" << loaded.error << \"\\n\";\n"
               << "        return 1;\n"
               << "    }\n"
               << "    const auto &m = loaded.manifest;\n"
               << "    std::string assetRoot = sos::AssetPaths::pathToUtf8(manifestPath.parent_path());\n"
               << "    sos::SceneManager scenes;\n"
               << "    for (const auto &entry : m.scenes) {\n"
               << "        scenes.add(entry.name, [p = entry.path, assetRoot, u = m.uiHudPath]() {\n"
               << "            return std::make_unique<sos::DataDrivenScene>(p, assetRoot, u);\n"
               << "        });\n"
               << "    }\n"
               << "    bool smoke = false;\n"
               << "    for (int i = 1; i < argc; ++i)\n"
               << "        if (std::string(argv[i]) == \"--smoke-test\") smoke = true;\n"
               << "    sos::GameHost host(m.toGraphicsSettings(), argc > 0 && argv && argv[0] ? argv[0] : \"\");\n"
               << "    return host.run(scenes, smoke);\n"
               << "}\n";
            ++res.filesCopied;
        }
    }

    res.ok = true;
    return res;
}

} // namespace sos::editor
