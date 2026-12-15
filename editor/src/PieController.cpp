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

bool PieController::stopPlay(Scene &scene, EditorState &state, AudioMixer *mixer) {
    if (state.mode == EditorMode::Edit || prePlaySnapshot_.empty())
        return false;
    if (mixer)
        mixer->stopAll(0.015f, true);

    auto res = SceneSerializer::deserialize(prePlaySnapshot_, scene, true, snapshotOpt_);
    scene.rig.resetFollowState();
    state.selectedId = scene.find(prePlaySelectedId_) ? prePlaySelectedId_ : 0;
    state.mode = EditorMode::Edit;
    state.pieViewportFocused = false;
    prePlaySnapshot_.clear();
    prePlaySelectedId_ = 0;
    return res.ok;
}

} // namespace sos::editor
