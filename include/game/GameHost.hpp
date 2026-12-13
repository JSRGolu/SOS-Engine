#pragma once
#include "input/InputMap.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/SceneManager.hpp"

namespace sos {
/// Runs registered scenes in one SFML window. Native resources remain on the calling thread.
class GameHost {
    GraphicsSettings settings;
    InputMap bindings = InputMap::defaults();

  public:
    GameHost() = default;
    explicit GameHost(GraphicsSettings graphics) : settings(std::move(graphics)) {}
    const GraphicsSettings &graphics() const { return settings; }
    InputMap &inputMap() { return bindings; }
    const InputMap &inputMap() const { return bindings; }
    int run(SceneManager &, bool smokeTest = false);
};
} // namespace sos
