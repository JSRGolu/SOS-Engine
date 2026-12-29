#include "editor/AssetDatabase.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/TextureLoader.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>

namespace sos::editor {
namespace {

std::string toLowerCopy(std::string_view s) {
    std::string out(s);
    for (char &c : out)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool endsWith(std::string_view s, std::string_view suf) {
    return s.size() >= suf.size() && s.substr(s.size() - suf.size()) == suf;
}

bool containsI(std::string_view hay, std::string_view needle) {
    if (needle.empty())
        return true;
    auto h = toLowerCopy(hay);
    auto n = toLowerCopy(needle);
    return h.find(n) != std::string::npos;
}

TextureImagePtr makeThumbnail64(const TextureImagePtr &src) {
    if (!src || !src->valid())
        return {};
    constexpr unsigned kDst = 64;
    auto dst = std::make_shared<TextureImage>();
    dst->width = kDst;
    dst->height = kDst;
    dst->srgb = true;
    dst->topDown = true;
    dst->pixels.resize(std::size_t(kDst) * kDst * 4);
    for (unsigned y = 0; y < kDst; ++y) {
        unsigned sy = (y * src->height) / kDst;
        if (!src->topDown)
            sy = (src->height - 1) - sy;
        for (unsigned x = 0; x < kDst; ++x) {
            unsigned sx = (x * src->width) / kDst;
            std::size_t si = (std::size_t(sy) * src->width + sx) * 4;
            std::size_t di = (std::size_t(y) * kDst + x) * 4;
            dst->pixels[di + 0] = src->pixels[si + 0];
            dst->pixels[di + 1] = src->pixels[si + 1];
            dst->pixels[di + 2] = src->pixels[si + 2];
            dst->pixels[di + 3] = src->pixels[si + 3];
        }
    }
    return dst;
}

} // namespace

AssetKind AssetDatabase::classifyPath(std::string_view relPath, bool isDir) {
    if (isDir)
        return AssetKind::Folder;
    std::string low = toLowerCopy(relPath);
    if (endsWith(low, ".sosprefab.json")) return AssetKind::Prefab;
    if (endsWith(low, ".sosmat.json")) return AssetKind::Material;
    if (endsWith(low, ".ui.json")) return AssetKind::UiDoc;
    if (endsWith(low, ".sos.json") || endsWith(low, ".scene.json")) return AssetKind::Scene;
    if (endsWith(low, ".glb") || endsWith(low, ".gltf") || endsWith(low, ".obj"))
        return AssetKind::Model;
    if (endsWith(low, ".png") || endsWith(low, ".jpg") || endsWith(low, ".jpeg") ||
        endsWith(low, ".tga") || endsWith(low, ".bmp"))
        return AssetKind::Texture;
    if (endsWith(low, ".wav") || endsWith(low, ".wave") || endsWith(low, ".mp3") ||
        endsWith(low, ".flac") || endsWith(low, ".ogg"))
        return AssetKind::Audio;
    if (endsWith(low, ".ttf") || endsWith(low, ".otf")) return AssetKind::Font;
    if (endsWith(low, ".json")) return AssetKind::Scene;
    return AssetKind::Other;
}

const char *AssetDatabase::kindBadge(AssetKind kind) {
    switch (kind) {
    case AssetKind::Folder: return "DIR";
    case AssetKind::Model: return "3D";
    case AssetKind::Texture: return "TEX";
    case AssetKind::Material: return "MAT";
    case AssetKind::Audio: return "SND";
    case AssetKind::Font: return "TTF";
    case AssetKind::Scene: return "SCN";
    case AssetKind::Prefab: return "PFB";
    case AssetKind::UiDoc: return "UI";
    default: return "FILE";
    }
}

const char *AssetDatabase::dragPayloadType(AssetKind kind) {
    switch (kind) {
    case AssetKind::Model: return "asset:model";
    case AssetKind::Texture: return "asset:texture";
    case AssetKind::Material: return "asset:material";
    case AssetKind::Audio: return "asset:audio";
    case AssetKind::Scene: return "asset:scene";
    case AssetKind::Prefab: return "asset:prefab";
    case AssetKind::UiDoc: return "asset:uidoc";
    default: return "asset:other";
    }
}

std::string AssetDatabase::defaultImportFolder(AssetKind kind) {
    switch (kind) {
    case AssetKind::Model: return "Assets/Models";
    case AssetKind::Texture: return "Assets/Textures";
    case AssetKind::Material: return "Assets/Materials";
    case AssetKind::Audio: return "Assets/Audio";
    case AssetKind::Font: return "Assets/Fonts";
    case AssetKind::Scene: return "Scenes";
    case AssetKind::Prefab: return "Prefabs";
    case AssetKind::UiDoc: return "UI";
    default: return "Assets";
    }
}

void AssetDatabase::setRoot(const std::string &rootDirUtf8) {
    if (rootDir_ == rootDirUtf8)
        return;
    rootDir_ = rootDirUtf8;
    thumbnails_.clear();
    thumbTimestamps_.clear();
    lastFingerprint_ = 0;
    refresh();
}

void AssetDatabase::refresh() {
    folders_.clear();
    entries_.clear();
    folders_.push_back("");
    if (rootDir_.empty())
        return;

    auto rootPath = AssetPaths::utf8ToPath(rootDir_);
    std::error_code ec;
    if (!std::filesystem::is_directory(rootPath, ec) || ec)
        return;

    std::uint64_t fp = 14695981039346656037ull;
    auto mix = [&](std::uint64_t v) {
        fp ^= v;
        fp *= 1099511628211ull;
    };

    for (auto it = std::filesystem::recursive_directory_iterator(
             rootPath, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        const auto &p = it->path();
        std::string fname = AssetPaths::pathToUtf8(p.filename());
        if (!fname.empty() && fname[0] == '.') {
            if (it->is_directory(ec))
                it.disable_recursion_pending();
            continue;
        }
        if (fname == "build" || fname == ".git") {
            if (it->is_directory(ec))
                it.disable_recursion_pending();
            continue;
        }
        auto rel = std::filesystem::relative(p, rootPath, ec);
        if (ec || rel.empty())
            continue;
        std::string relStr = AssetPaths::pathToUtf8(rel);
        std::replace(relStr.begin(), relStr.end(), '\\', '/');
        if (endsWith(toLowerCopy(relStr), ".sosproj"))
            continue;

        bool isDir = it->is_directory(ec);
        std::string parent;
        if (auto slash = relStr.rfind('/'); slash != std::string::npos)
            parent = relStr.substr(0, slash);

        AssetEntry entry;
        entry.name = fname;
        entry.relPath = relStr;
        entry.parentFolder = parent;
        entry.kind = classifyPath(relStr, isDir);
        if (!isDir) {
            entry.fileSize = it->file_size(ec);
            auto wt = it->last_write_time(ec);
            if (!ec)
                entry.writeTicks = std::int64_t(wt.time_since_epoch().count());
        } else {
            folders_.push_back(relStr);
        }
        mix(entry.fileSize);
        mix(std::uint64_t(entry.writeTicks));
        mix(std::uint64_t(relStr.size()));
        entries_.push_back(std::move(entry));
    }

    std::sort(folders_.begin() + 1, folders_.end());
    std::sort(entries_.begin(), entries_.end(), [](const AssetEntry &a, const AssetEntry &b) {
        if ((a.kind == AssetKind::Folder) != (b.kind == AssetKind::Folder))
            return a.kind == AssetKind::Folder;
        return a.name < b.name;
    });
    lastFingerprint_ = fp;
}

void AssetDatabase::update(float dt) {
    thumbBudgetRemaining_ = 2;
    pollTimer_ += dt;
    if (pollTimer_ >= 1.5f) {
        pollTimer_ = 0.f;
        refresh();
    }
}

std::vector<const AssetEntry *> AssetDatabase::query(std::string_view folder,
                                                     std::string_view search,
                                                     int kindFilter) const {
    std::vector<const AssetEntry *> out;
    const bool searching = !search.empty() || kindFilter >= 0;
    for (const auto &e : entries_) {
        if (searching) {
            if (e.kind == AssetKind::Folder)
                continue;
            if (kindFilter >= 0 && int(e.kind) != kindFilter)
                continue;
            if (!containsI(e.name, search) && !containsI(e.relPath, search))
                continue;
            if (!folder.empty() && e.parentFolder != folder &&
                e.relPath.rfind(std::string(folder) + "/", 0) != 0)
                continue;
            out.push_back(&e);
        } else {
            if (e.parentFolder == folder)
                out.push_back(&e);
        }
    }
    return out;
}

TextureImagePtr AssetDatabase::thumbnailFor(const AssetEntry &entry, const ProjectWorkspace &ws) {
    if (entry.kind != AssetKind::Texture)
        return {};
    auto it = thumbnails_.find(entry.relPath);
    if (it != thumbnails_.end() && thumbTimestamps_[entry.relPath] == entry.writeTicks)
        return it->second;
    if (thumbBudgetRemaining_ <= 0)
        return it != thumbnails_.end() ? it->second : TextureImagePtr{};
    --thumbBudgetRemaining_;
    auto res = TextureLoader::loadAlbedo(ws.resolvePath(entry.relPath), false);
    TextureImagePtr thumb = (res && res.value) ? makeThumbnail64(res.value) : TextureImagePtr{};
    thumbnails_[entry.relPath] = thumb;
    thumbTimestamps_[entry.relPath] = entry.writeTicks;
    return thumb;
}

} // namespace sos::editor
