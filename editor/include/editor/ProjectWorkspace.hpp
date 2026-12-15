#pragma once
#include "assets/AssetCache.hpp"
#include "scene/SceneSerializer.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sos::editor {

struct ProjectManifest {
    std::string name = "Untitled Project";
    std::string engineVersion = "1.0";
    std::string assetsDir = "Assets";
    std::string scenesDir = "Scenes";
    std::string prefabsDir = "Prefabs";
    std::string materialsDir = "Assets/Materials";
    std::string uiDir = "UI";
    std::string startupScene = "Scenes/Main.sos.json";
    std::vector<std::string> recentScenes;
};

/// Manages an active .sosproj workspace directory, folder scaffolding, and relative asset paths.
class ProjectWorkspace {
    std::string rootDir_;
    std::string projectFilePath_;
    ProjectManifest manifest_;
    bool open_ = false;

  public:
    bool createProject(const std::string &directoryUtf8, const std::string &projectName);
    bool openProject(const std::string &sosprojFileUtf8);
    bool openFolder(const std::string &directoryUtf8);
    bool saveManifest() const;

    bool isOpen() const { return open_; }
    const std::string &rootDir() const { return rootDir_; }
    const std::string &projectFilePath() const { return projectFilePath_; }
    const ProjectManifest &manifest() const { return manifest_; }
    ProjectManifest &manifest() { return manifest_; }

    std::filesystem::path resolvePath(std::string_view relOrAbs) const;
    std::string resolveUtf8(std::string_view relOrAbs) const;
    std::string makeRelative(std::string_view absOrRel) const;

    /// Copies an external file into `targetRelFolder` (e.g. "Assets/Models") and returns its project-relative path.
    std::string importExternalFile(const std::string &srcPathUtf8,
                                   std::string_view targetRelFolder = "Assets") const;

    void recordRecentScene(std::string_view relOrAbsPath);

    SceneSerializeOptions serializeOptions(AssetCache *cache, bool preserveIds = false) const {
        return {rootDir_, cache, preserveIds};
    }
};

} // namespace sos::editor
