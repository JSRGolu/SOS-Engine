#include "editor/PieController.hpp"
#include "scene/SceneSerializer.hpp"

namespace sos::editor {

bool PieController::startPlay(Scene &scene, EditorState &state,
                              const SceneSerializeOptions &opt) {
    if (state.mode != EditorMode::Edit)
        return false;
    snapshotOpt_ = opt;
    snapshotOpt_.preserveIds = true;
    prePlaySnapshot_ = SceneSerializer::serialize(scene, opt.assetRoot);
    prePlaySelectedId_ = state.selectedId;
    hadNavMesh_ = (scene.navMesh != nullptr && scene.navMesh->valid());
    prePlayNavMesh_ = scene.navMesh;
    prePlayAssetRoot_ = scene.audio.assetRoot();
    if (!opt.assetRoot.empty())
        scene.audio.setAssetRoot(opt.assetRoot);
    state.mode = EditorMode::Playing;
    state.pieViewportFocused = true;
    return true;
}

void PieController::togglePause(EditorState &state) {
    if (state.mode == EditorMode::Playing) {
        state.mode = EditorMode::Paused;
        state.pieViewportFocused = false;
    } else if (state.mode == EditorMode::Paused) {
        state.mode = EditorMode::Playing;
    }
}

void PieController::stepFrame(Scene &scene, EditorState &state) {
    if (state.mode == EditorMode::Paused) {
        scene.tick(1.0 / 60.0, GameInput{});
    }
}

bool PieController::stopPlay(Scene &scene, EditorState &state) {
    if (state.mode == EditorMode::Edit || prePlaySnapshot_.empty())
        return false;
    scene.audio.stopAll(0.015f, true);

    std::shared_ptr<NavMesh> fallbackNav = std::move(prePlayNavMesh_);
    const bool restoreNav = hadNavMesh_;
    const std::string savedRoot =
        !prePlayAssetRoot_.empty() ? prePlayAssetRoot_ : snapshotOpt_.assetRoot;

    auto res = SceneSerializer::deserialize(prePlaySnapshot_, scene, true, snapshotOpt_);
    if (!savedRoot.empty())
        scene.audio.setAssetRoot(savedRoot);
    if (restoreNav) {
        auto rebaked = NavMesh::bakeFromScene(scene);
        scene.navMesh = (rebaked && rebaked->valid()) ? std::move(rebaked) : std::move(fallbackNav);
    }
    scene.rig.resetFollowState();
    state.selectedId = scene.find(prePlaySelectedId_) ? prePlaySelectedId_ : 0;
    state.mode = EditorMode::Edit;
    state.pieViewportFocused = false;
    prePlaySnapshot_.clear();
    prePlaySelectedId_ = 0;
    hadNavMesh_ = false;
    prePlayAssetRoot_.clear();
    return res.ok;
}

} // namespace sos::editor
