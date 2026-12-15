#pragma once
#include "audio/AudioMixer.hpp"
#include "editor/EditorState.hpp"
#include "scene/Scene.hpp"
#include "scene/SceneSerializer.hpp"
#include <cstdint>
#include <string>

namespace sos::editor {

/// Manages Play-in-Editor (Play / Pause / Step / Stop) with ID-preserving Scene snapshots.
class PieController {
    std::string prePlaySnapshot_;
    std::uint64_t prePlaySelectedId_ = 0;
    SceneSerializeOptions snapshotOpt_{};

  public:
    bool startPlay(Scene &scene, EditorState &state, const SceneSerializeOptions &opt = {});
    void togglePause(EditorState &state);
    void stepFrame(Scene &scene, EditorState &state);
    bool stopPlay(Scene &scene, EditorState &state, AudioMixer *mixer = nullptr);
    bool active() const { return !prePlaySnapshot_.empty(); }
};

} // namespace sos::editor
