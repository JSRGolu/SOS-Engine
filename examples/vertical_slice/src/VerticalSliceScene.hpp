#pragma once
#include "assets/AssetCache.hpp"
#include "game/UiDocument.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <memory>
#include <string>
#include <string_view>

namespace vertical_slice {

/// Resolves the vertical_slice/assets directory across executable, CWD, and compile-time paths.
std::string resolveVerticalSliceAssetsDir(std::string_view executablePath = {});

/// Deterministically sculpts and paints the Outpost Dawn heightfield terrain.
void populateOutpostTerrain(sos::TerrainAsset &ta);

/// Populates a complete authoring Scene with all 15 vertical-slice features.
/// When `saveGeneratedAssets` is true, writes `terrain/outpost.sosterrain`,
/// `nav/outpost.sosnav`, and `Scenes/Main.sos.json` into `assetRoot`.
bool buildVerticalSliceAuthoringScene(sos::Scene &scene, const std::string &assetRoot,
                                      bool saveGeneratedAssets = false);

/// Playable Vertical-Slice Scene loading authored Main.sos.json, outpost.sosnav, and hud.ui.json.
class VerticalSliceScene final : public sos::Scene {
    std::string assetRoot_;
    sos::AssetCache assetCache_;
    std::unique_ptr<sos::UiDocument> hudDoc_;
    sos::UiBindings hudBindings_;
    bool loaded_ = false;
    std::string lastError_;

  public:
    explicit VerticalSliceScene(std::string assetRoot = {});
    ~VerticalSliceScene() override;

    void build() override;
    void drawUi(sos::UiContext &ui) override;

    bool isLoaded() const { return loaded_; }
    const std::string &lastError() const { return lastError_; }
    const std::string &assetRoot() const { return assetRoot_; }
};

} // namespace vertical_slice
