#pragma once
#include "game/GameInput.hpp"
#include "input/InputMap.hpp"
#include "input/MovementKeys.hpp"
#include "input/RelativeMouse.hpp"
#include <array>
#include <optional>

namespace starta {

struct WindowFrame {
    GameInput game;
    bool close = false, restart = false;
    bool toggleStats = false, cycleScale = false, cycleAa = false; // F3, Shift+F3, F4
    bool toggleMenu = false;                                       // F1 / Pad Start
    bool escapePressed = false;                                    // Esc (arbitrated by GameHost)
    bool cancelBinding = false;                                    // Esc while rebinding
    std::optional<InputBinding> capturedBinding;
    bool navUp = false, navDown = false, navLeft = false, navRight = false, navAccept = false;
    std::string textEntered;
    bool keyBackspace = false, keyDelete = false, keyEnter = false, keyTab = false;
    bool keyHome = false, keyEnd = false;
    bool keyCopy = false, keyPaste = false, keySelectAll = false;
    std::optional<unsigned> selection;
};

class GameWindowInput {
    sf::Window &window;
    RelativeMouse mouse;
    MovementKeys keys;
    bool captured = false;

    std::array<bool, std::size_t(KeyCode::Count)> keyDown_{};
    std::array<bool, std::size_t(KeyCode::Count)> prevKeyDown_{};
    std::array<bool, std::size_t(MouseButton::Count)> mouseDown_{};
    std::array<bool, std::size_t(MouseButton::Count)> prevMouseDown_{};
    std::array<bool, std::size_t(GamepadButton::Count)> padDown_{};
    std::array<bool, std::size_t(GamepadButton::Count)> prevPadDown_{};

    int activeJoystick_ = -1;
    TriggerCalibrator leftTrigCal_;
    TriggerCalibrator rightTrigCal_;

    void capture(bool);
    void pollGamepad(GameInput &out, float deadzone);
    ButtonState evalBinding(InputBinding b) const;

  public:
    explicit GameWindowInput(sf::Window &w) : window(w), mouse(w) {}
    WindowFrame poll(bool firstPerson, bool uiCapturesMouse = false,
                     bool uiCapturesKeyboard = false, bool captureNextBinding = false,
                     const InputMap *bindings = nullptr);
    void release();
};

} // namespace starta
