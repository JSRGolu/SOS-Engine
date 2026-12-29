#pragma once
#include "input/InputMap.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/SceneManager.hpp"
#include <string>

namespace sos {

struct HostUiSoundClips {
    std::string hover;
    std::string click;
    std::string toggle;
    std::string slider;
    std::string testChime;
};

/// Runs registered scenes in one SDL3 + Filament window. Native resources remain on the calling thread.
class GameHost {
    GraphicsSettings settings;
    InputMap bindings = InputMap::defaults();
    std::string executablePath_;
    HostUiSoundClips uiClips_{};

  public:
    GameHost() = default;
    explicit GameHost(GraphicsSettings graphics, std::string executablePath = {})
        : settings(std::move(graphics)), executablePath_(std::move(executablePath)) {}
    void setExecutablePath(std::string path) { executablePath_ = std::move(path); }
    const std::string &executablePath() const { return executablePath_; }
    void setUiSoundClips(HostUiSoundClips clips) { uiClips_ = std::move(clips); }
    const GraphicsSettings &graphics() const { return settings; }
    InputMap &inputMap() { return bindings; }
    const InputMap &inputMap() const { return bindings; }
    int run(SceneManager &, bool smokeTest = false);
};
} // namespace sos
