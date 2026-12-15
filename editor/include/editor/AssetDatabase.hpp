#pragma once
#include "assets/AssetCache.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "render/MaterialAsset.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sos::editor {

enum class AssetKind : std::uint8_t {
    Folder = 0,
    Model,    // .glb, .gltf, .obj
    Texture,  // .png, .jpg, .jpeg, .tga, .bmp
    Material, // .sosmat.json
    Audio,    // .wav
    Font,     // .ttf, .otf
    Scene,    // .sos.json, .scene.json
    Prefab,   // .sosprefab.json
    UiDoc,    // .ui.json
    Other
};

struct AssetEntry {
    std::string name;
    std::string relPath;      // POSIX path relative to ProjectWorkspace::rootDir()
    std::string parentFolder; // "" for root, else relative folder path
    AssetKind kind = AssetKind::Other;
    std::uintmax_t fileSize = 0;
    std::int64_t writeTicks = 0;
};

/// Non-blocking project asset scanner, classifier, and budgeted thumbnail cache (pure SosEditorLib).
class AssetDatabase {
    std::string rootDir_;
    std::vector<std::string> folders_; // Includes "" (project root) + sorted relative folders
    std::vector<AssetEntry> entries_;
    float pollTimer_ = 0.f;
    std::uint64_t lastFingerprint_ = 0;

    // Downscaled 64x64 top-down UI thumbnails (max 2 decoded per frame to avoid UI hitches)
    std::unordered_map<std::string, TextureImagePtr> thumbnails_;
    std::unordered_map<std::string, std::int64_t> thumbTimestamps_;
    int thumbBudgetRemaining_ = 2;

  public:
    static AssetKind classifyPath(std::string_view relPath, bool isDir);
    static const char *kindBadge(AssetKind kind);
    static const char *dragPayloadType(AssetKind kind);
    static std::string defaultImportFolder(AssetKind kind);

    void setRoot(const std::string &rootDirUtf8);
    void refresh();
    void update(float dt); // Throttled automatic refresh (~1.5s) + resets per-frame thumbnail budget
    void beginFrameThumbnailBudget(int maxDecodes = 2) { thumbBudgetRemaining_ = maxDecodes; }

    const std::vector<std::string> &folders() const { return folders_; }
    const std::vector<AssetEntry> &entries() const { return entries_; }

    /// Returns filtered entries inside `folder` (or across entire project when `search` is non-empty).
    std::vector<const AssetEntry *> query(std::string_view folder, std::string_view search,
                                          int kindFilter = -1) const;

    /// Returns cached 64x64 top-down thumbnail for Texture assets (decoding within per-frame budget).
    TextureImagePtr thumbnailFor(const AssetEntry &entry, const ProjectWorkspace &ws);
};

} // namespace sos::editor
