#include "editor/ProjectWorkspace.hpp"
#include "assets/AssetPaths.hpp"
#include "scene/JsonHelpers.hpp"
#include <algorithm>
#include <cctype>

namespace sos::editor {
namespace {

std::string normalizeSlashes(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

std::string sanitizeFileName(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ')
            out.push_back(c);
    }
    if (out.empty())
        out = "SosProject";
    return out;
}

void ensureProjectFolders(const std::filesystem::path &root) {
    std::error_code ec;
    const char *dirs[] = {"Assets",          "Assets/Models", "Assets/Textures",
                          "Assets/Materials", "Assets/Audio", "Assets/Fonts",
                          "Scenes",          "Prefabs",       "UI"};
    for (const char *d : dirs)
        std::filesystem::create_directories(root / d, ec);
}

} // namespace

bool ProjectWorkspace::createProject(const std::string &directoryUtf8,
                                     const std::string &projectName) {
    if (directoryUtf8.empty())
        return false;
    auto root = AssetPaths::utf8ToPath(directoryUtf8);
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec)
        return false;

    ensureProjectFolders(root);
    manifest_ = ProjectManifest{};
    manifest_.name = projectName.empty() ? "SOS Project" : projectName;
    rootDir_ = normalizeSlashes(AssetPaths::pathToUtf8(std::filesystem::weakly_canonical(root, ec)));
    if (rootDir_.empty())
        rootDir_ = normalizeSlashes(directoryUtf8);
    projectFilePath_ =
        rootDir_ + "/" + sanitizeFileName(manifest_.name) + ".sosproj";
    open_ = true;
    return saveManifest();
}

bool ProjectWorkspace::openProject(const std::string &sosprojFileUtf8) {
    if (sosprojFileUtf8.empty())
        return false;
    auto fp = AssetPaths::utf8ToPath(sosprojFileUtf8);
    std::error_code ec;
    if (std::filesystem::is_directory(fp, ec))
        return openFolder(sosprojFileUtf8);
    if (!std::filesystem::is_regular_file(fp, ec) || ec)
        return false;

    nlohmann::json doc;
    if (!loadJsonFile(fp, doc) || !doc.is_object())
        return false;

    manifest_ = ProjectManifest{};
    manifest_.name = doc.value("name", AssetPaths::pathToUtf8(fp.stem()));
    manifest_.engineVersion = doc.value("engineVersion", std::string("2.0"));
    manifest_.assetsDir = doc.value("assetsDir", std::string("Assets"));
    manifest_.scenesDir = doc.value("scenesDir", std::string("Scenes"));
    manifest_.prefabsDir = doc.value("prefabsDir", std::string("Prefabs"));
    manifest_.materialsDir = doc.value("materialsDir", std::string("Assets/Materials"));
    manifest_.uiDir = doc.value("uiDir", std::string("UI"));
    manifest_.startupScene = doc.value("startupScene", std::string("Scenes/Main.sos.json"));
    if (doc.contains("recentScenes") && doc["recentScenes"].is_array())
        manifest_.recentScenes = doc["recentScenes"].get<std::vector<std::string>>();

    auto root = fp.parent_path();
    ensureProjectFolders(root);
    rootDir_ = normalizeSlashes(AssetPaths::pathToUtf8(std::filesystem::weakly_canonical(root, ec)));
    if (rootDir_.empty())
        rootDir_ = normalizeSlashes(AssetPaths::pathToUtf8(root));
    projectFilePath_ = normalizeSlashes(AssetPaths::pathToUtf8(fp));
    open_ = true;
    return true;
}

bool ProjectWorkspace::openFolder(const std::string &directoryUtf8) {
    if (directoryUtf8.empty())
        return false;
    auto root = AssetPaths::utf8ToPath(directoryUtf8);
    std::error_code ec;
    if (!std::filesystem::exists(root, ec))
        std::filesystem::create_directories(root, ec);
    // If a .sosproj already exists in this folder, open it directly.
    for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".sosproj")
            return openProject(AssetPaths::pathToUtf8(entry.path()));
    }
    std::string name = AssetPaths::pathToUtf8(root.filename());
    return createProject(directoryUtf8, name.empty() ? "SOS Workspace" : name);
}

bool ProjectWorkspace::saveManifest() const {
    if (projectFilePath_.empty())
        return false;
    nlohmann::json doc = {
        {"name", manifest_.name},
        {"engineVersion", manifest_.engineVersion},
        {"assetsDir", manifest_.assetsDir},
        {"scenesDir", manifest_.scenesDir},
        {"prefabsDir", manifest_.prefabsDir},
        {"materialsDir", manifest_.materialsDir},
        {"uiDir", manifest_.uiDir},
        {"startupScene", manifest_.startupScene},
        {"recentScenes", manifest_.recentScenes},
    };
    return saveJsonFile(AssetPaths::utf8ToPath(projectFilePath_), doc);
}

std::filesystem::path ProjectWorkspace::resolvePath(std::string_view relOrAbs) const {
    auto p = AssetPaths::utf8ToPath(std::string(relOrAbs));
    if (p.is_absolute() || rootDir_.empty())
        return p;
    return AssetPaths::utf8ToPath(rootDir_) / p;
}

std::string ProjectWorkspace::resolveUtf8(std::string_view relOrAbs) const {
    return normalizeSlashes(AssetPaths::pathToUtf8(resolvePath(relOrAbs)));
}

std::string ProjectWorkspace::makeRelative(std::string_view absOrRel) const {
    std::string norm = normalizeSlashes(std::string(absOrRel));
    if (rootDir_.empty() || norm.empty())
        return norm;
    auto p = AssetPaths::utf8ToPath(norm);
    if (!p.is_absolute())
        return norm;
    std::error_code ec;
    auto rel = std::filesystem::relative(p, AssetPaths::utf8ToPath(rootDir_), ec);
    if (!ec && !rel.empty()) {
        std::string rs = normalizeSlashes(AssetPaths::pathToUtf8(rel));
        if (rs.rfind("..", 0) != 0)
            return rs;
    }
    return norm;
}

std::string ProjectWorkspace::importExternalFile(const std::string &srcPathUtf8,
                                                 std::string_view targetRelFolder) const {
    if (!open_ || srcPathUtf8.empty())
        return {};
    auto src = AssetPaths::utf8ToPath(srcPathUtf8);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(src, ec) || ec)
        return {};
    // If already inside project, just return its relative path!
    std::string existingRel = makeRelative(srcPathUtf8);
    if (!AssetPaths::utf8ToPath(existingRel).is_absolute())
        return existingRel;

    auto dstDir = resolvePath(targetRelFolder);
    std::filesystem::create_directories(dstDir, ec);
    auto baseStem = src.stem();
    auto ext = src.extension();
    auto dst = dstDir / src.filename();
    for (int n = 1; std::filesystem::exists(dst, ec) && n < 999; ++n) {
        dst = dstDir / (AssetPaths::pathToUtf8(baseStem) + "_" + std::to_string(n) +
                        AssetPaths::pathToUtf8(ext));
    }
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
        return {};
    return makeRelative(AssetPaths::pathToUtf8(dst));
}

void ProjectWorkspace::recordRecentScene(std::string_view relOrAbsPath) {
    if (relOrAbsPath.empty())
        return;
    std::string rel = makeRelative(relOrAbsPath);
    auto &rc = manifest_.recentScenes;
    rc.erase(std::remove(rc.begin(), rc.end(), rel), rc.end());
    rc.insert(rc.begin(), rel);
    if (rc.size() > 8)
        rc.resize(8);
    if (open_)
        saveManifest();
}

} // namespace sos::editor
