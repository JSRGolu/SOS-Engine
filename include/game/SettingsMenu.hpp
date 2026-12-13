#pragma once
#include "audio/AudioDsp.hpp"
#include "audio/AudioMixer.hpp"
#include "game/UiContext.hpp"
#include "input/InputMap.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/SceneLighting.hpp"
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace sos {

struct SettingsAudioState {
    std::array<float, audioBusCount> volumes{1.f, 1.f, 1.f, 1.f, 1.f};
    std::array<bool, audioBusCount> muted{false, false, false, false, false};
    ReverbPreset reverb = ReverbPreset::None;
};

struct SettingsActions {
    bool resume = false;
    bool restartScene = false;
    bool quitApp = false;
    bool playTestChime = false;
    bool resetSceneLook = false;
    bool saveConfig = false;
    bool graphicsChanged = false;
    bool audioChanged = false;
    bool controlsChanged = false;
};

/// Built-in 4-tab live in-game Settings & Pause overlay (pure SosCore, headless-testable).
class SettingsMenu {
  public:
    bool open = false;
    bool pauseSimulation = false;
    int activeTab = 0; // 0: Graphics, 1: Post, 2: Audio, 3: Controls
    std::string listeningAction;
    int listeningSlot = 0;
    int controlsScroll = 0;
    std::array<float, 4> tabScroll{0.f, 0.f, 0.f, 0.f};

    bool isListening() const { return !listeningAction.empty(); }
    void cancelListening() { listeningAction.clear(); }

    bool applyCapturedBinding(InputMap &bindings, InputBinding captured);

    SettingsActions draw(UiContext &ui, GraphicsSettings &gfx, std::optional<float> &chosenScale,
                         Antialiasing &chosenAa, bool &statsOverlay, SceneLighting &lighting,
                         SettingsAudioState &audio, InputMap &bindings, bool gamepadConnected,
                         std::string_view gamepadName);
};

} // namespace sos
