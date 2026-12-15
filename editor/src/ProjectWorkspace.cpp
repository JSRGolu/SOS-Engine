#include "editor/ProjectWorkspace.hpp"
#include "assets/AssetPaths.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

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

void writeJsonStr(std::ostringstream &out, std::string_view s) {
    out << '"';
    for (char c : s) {
        if (c == '"' || c == '\\')
            out << '\\';
        out << c;
    }
    out << '"';
}

std::string extractJsonString(std::string_view text, std::string_view key,
                              std::string_view fallback) {
    std::string needle = "\"" + std::string(key) + "\"";
    auto pos = text.find(needle);
    if (pos == std::string_view::npos)
        return std::string(fallback);
    pos = text.find(':', pos + needle.size());
    if (pos == std::string_view::npos)
        return std::string(fallback);
    pos = text.find('"', pos + 1);
    if (pos == std::string_view::npos)
        return std::string(fallback);
    ++pos;
    std::string out;
    while (pos < text.size() && text[pos] != '"') {
        if (text[pos] == '\\' && pos + 1 < text.size())
            ++pos;
        out.push_back(text[pos++]);
    }
    return out.empty() ? std::string(fallback) : out;
}

std::vector<std::string> extractJsonStringArray(std::string_view text, std::string_view key) {
    std::vector<std::string> res;
    std::string needle = "\"" + std::string(key) + "\"";
    auto pos = text.find(needle);
    if (pos == std::string_view::npos)
        return res;
    auto open = text.find('[', pos + needle.size());
    auto close = open != std::string_view::npos ? text.find(']', open + 1) : std::string_view::npos;
    if (open == std::string_view::npos || close == std::string_view::npos)
        return res;
    std::size_t i = open + 1;
    while (i < close) {
        auto q0 = text.find('"', i);
        if (q0 == std::string_view::npos || q0 >= close)
            break;
        ++q0;
        std::string item;
        while (q0 < close && text[q0] != '"') {
            if (text[q0] == '\\' && q0 + 1 < close)
                ++q0;
            item.push_back(text[q0++]);
        }
        if (!item.empty())
            res.push_back(std::move(item));
        i = q0 + 1;
    }
    return res;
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

    std::ifstream in(fp, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();

    manifest_ = ProjectManifest{};
    manifest_.name = extractJsonString(text, "name", AssetPaths::pathToUtf8(fp.stem()));
    manifest_.engineVersion = extractJsonString(text, "engineVersion", "1.0");
    manifest_.assetsDir = extractJsonString(text, "assetsDir", "Assets");
    manifest_.scenesDir = extractJsonString(text, "scenesDir", "Scenes");
    manifest_.prefabsDir = extractJsonString(text, "prefabsDir", "Prefabs");
    manifest_.materialsDir = extractJsonString(text, "materialsDir", "Assets/Materials");
    manifest_.uiDir = extractJsonString(text, "uiDir", "UI");
    manifest_.startupScene = extractJsonString(text, "startupScene", "Scenes/Main.sos.json");
    manifest_.recentScenes = extractJsonStringArray(text, "recentScenes");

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
    std::ostringstream out;
    out << "{\n";
    out << "  \"name\": "; writeJsonStr(out, manifest_.name); out << ",\n";
    out << "  \"engineVersion\": "; writeJsonStr(out, manifest_.engineVersion); out << ",\n";
    out << "  \"assetsDir\": "; writeJsonStr(out, manifest_.assetsDir); out << ",\n";
    out << "  \"scenesDir\": "; writeJsonStr(out, manifest_.scenesDir); out << ",\n";
    out << "  \"prefabsDir\": "; writeJsonStr(out, manifest_.prefabsDir); out << ",\n";
    out << "  \"materialsDir\": "; writeJsonStr(out, manifest_.materialsDir); out << ",\n";
    out << "  \"uiDir\": "; writeJsonStr(out, manifest_.uiDir); out << ",\n";
    out << "  \"startupScene\": "; writeJsonStr(out, manifest_.startupScene); out << ",\n";
    out << "  \"recentScenes\": [";
    for (std::size_t i = 0; i < manifest_.recentScenes.size(); ++i) {
        if (i > 0)
            out << ", ";
        writeJsonStr(out, manifest_.recentScenes[i]);
    }
    out << "]\n}\n";
    std::ofstream f(AssetPaths::utf8ToPath(projectFilePath_), std::ios::binary | std::ios::trunc);
    if (!f)
        return false;
    f << out.str();
    return bool(f);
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
