#pragma once
#include "game/GameInput.hpp"
#include "game/UiContext.hpp"
#include "input/InputMap.hpp"
#include "platform/SdlWindow.hpp"
#include <array>
#include <optional>
#include <string>

struct SDL_Gamepad;

namespace sos {

struct SdlFrameEvents {
    bool quitRequested = false;
    bool resized = false;
    bool focusLost = false;
    bool toggleMenu = false;
    bool escapePressed = false;
    bool toggleStats = false;
    bool cycleScale = false;
    bool cycleAa = false;
    bool restart = false;
    std::optional<std::size_t> selection;
    std::optional<InputBinding> capturedBinding;
    GameInput game{};
    UiInput ui{};
};

/// Pumps SDL3 events into engine GameInput & UiInput (SosEngineLib).
class SdlInput {
    SdlWindow &window_;
    SDL_Gamepad *gamepad_ = nullptr;
    std::array<bool, std::size_t(KeyCode::Count)> keys_{};
    std::array<bool, std::size_t(KeyCode::Count)> prevKeys_{};
    std::array<bool, std::size_t(KeyCode::Count)> keysPressed_{};
    std::array<bool, std::size_t(KeyCode::Count)> keysReleased_{};
    std::array<bool, std::size_t(MouseButton::Count)> mouseBtns_{};
    std::array<bool, std::size_t(MouseButton::Count)> prevMouseBtns_{};
    std::array<bool, std::size_t(MouseButton::Count)> mousePressed_{};
    std::array<bool, std::size_t(MouseButton::Count)> mouseReleased_{};
    std::array<bool, std::size_t(GamepadButton::Count)> padBtns_{};
    std::array<bool, std::size_t(GamepadButton::Count)> prevPadBtns_{};
    std::array<bool, std::size_t(GamepadButton::Count)> padPressed_{};
    std::array<bool, std::size_t(GamepadButton::Count)> padReleased_{};
    int prevPadNavX_ = 0;
    int prevPadNavY_ = 0;
    std::uint64_t lastClickMs_ = 0;
    float lastClickX_ = -999.f, lastClickY_ = -999.f;
    bool textInputActive_ = false;
    std::optional<InputBinding> lastCapturedBinding_;

    void openFirstGamepad();
    bool bindingDown(const InputBinding &b) const;
    bool bindingPressed(const InputBinding &b) const;
    bool bindingReleased(const InputBinding &b) const;

  public:
    explicit SdlInput(SdlWindow &window);
    ~SdlInput();
    SdlInput(const SdlInput &) = delete;
    SdlInput &operator=(const SdlInput &) = delete;

    SdlFrameEvents poll(float dt, bool captureMouse, bool uiMouse, bool uiKeyboard,
                        const InputMap *bindings = nullptr, bool captureBinding = false);
    std::optional<InputBinding> captureNextBinding();
    void releaseMouse();

    bool keyDown(KeyCode k) const {
        auto idx = std::size_t(k);
        return idx < keys_.size() && keys_[idx];
    }
    bool keyPressed(KeyCode k) const {
        auto idx = std::size_t(k);
        return idx < keys_.size() && (keysPressed_[idx] || (keys_[idx] && !prevKeys_[idx]));
    }
    bool mouseDown(MouseButton b) const {
        auto idx = std::size_t(b);
        return idx < mouseBtns_.size() && mouseBtns_[idx];
    }
};

} // namespace sos
