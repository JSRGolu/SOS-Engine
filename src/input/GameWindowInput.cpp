#include "input/GameWindowInput.hpp"
#include <SFML/Window/Joystick.hpp>
#include <algorithm>
#include <cmath>

namespace starta {
namespace {

KeyCode mapSfmlKey(sf::Keyboard::Key k) {
    using K = sf::Keyboard;
    if (k >= K::A && k <= K::Z)
        return KeyCode(std::uint16_t(KeyCode::A) + std::uint16_t(k - K::A));
    if (k >= K::Num0 && k <= K::Num9)
        return KeyCode(std::uint16_t(KeyCode::Num0) + std::uint16_t(k - K::Num0));
    if (k >= K::F1 && k <= K::F12)
        return KeyCode(std::uint16_t(KeyCode::F1) + std::uint16_t(k - K::F1));
    switch (k) {
    case K::Escape: return KeyCode::Escape;
    case K::Space: return KeyCode::Space;
    case K::Enter: return KeyCode::Enter;
    case K::Tab: return KeyCode::Tab;
    case K::Backspace: return KeyCode::Backspace;
    case K::Delete: return KeyCode::Delete;
    case K::Up: return KeyCode::Up;
    case K::Down: return KeyCode::Down;
    case K::Left: return KeyCode::Left;
    case K::Right: return KeyCode::Right;
    case K::LShift: return KeyCode::LShift;
    case K::RShift: return KeyCode::RShift;
    case K::LControl: return KeyCode::LCtrl;
    case K::RControl: return KeyCode::RCtrl;
    case K::LAlt: return KeyCode::LAlt;
    case K::RAlt: return KeyCode::RAlt;
    case K::Hyphen: return KeyCode::Minus;
    case K::Equal: return KeyCode::Equal;
    case K::LBracket: return KeyCode::LBracket;
    case K::RBracket: return KeyCode::RBracket;
    case K::Semicolon: return KeyCode::Semicolon;
    case K::Quote: return KeyCode::Apostrophe;
    case K::Comma: return KeyCode::Comma;
    case K::Period: return KeyCode::Period;
    case K::Slash: return KeyCode::Slash;
    case K::Backslash: return KeyCode::Backslash;
    case K::Tilde: return KeyCode::Grave;
    default: return KeyCode::Unknown;
    }
}

MouseButton mapSfmlMouse(sf::Mouse::Button b) {
    switch (b) {
    case sf::Mouse::Left: return MouseButton::Left;
    case sf::Mouse::Right: return MouseButton::Right;
    case sf::Mouse::Middle: return MouseButton::Middle;
    case sf::Mouse::XButton1: return MouseButton::Extra1;
    case sf::Mouse::XButton2: return MouseButton::Extra2;
    default: return MouseButton::Count;
    }
}

GamepadButton mapRawJoystickButton(unsigned btn) {
    switch (btn) {
    case 0: return GamepadButton::South;
    case 1: return GamepadButton::East;
    case 2: return GamepadButton::West;
    case 3: return GamepadButton::North;
    case 4: return GamepadButton::LeftBumper;
    case 5: return GamepadButton::RightBumper;
    case 6: return GamepadButton::Back;
    case 7: return GamepadButton::Start;
    case 8: return GamepadButton::LeftStick;
    case 9: return GamepadButton::RightStick;
    default: return GamepadButton::Count;
    }
}

ButtonState combine(ButtonState a, ButtonState b) {
    return {a.down || b.down, a.pressed || b.pressed, a.released || b.released};
}

} // namespace

void GameWindowInput::capture(bool active) {
    if (captured == active)
        return;
    captured = active;
    keys.clear();
    window.setMouseCursorVisible(!active);
    window.setMouseCursorGrabbed(active);
    mouse.capture(active);
}

void GameWindowInput::release() {
    capture(false);
    keys.clear();
    keyDown_.fill(false);
}

ButtonState GameWindowInput::evalBinding(InputBinding b) const {
    if (b.kind == BindingKind::Key && b.code < keyDown_.size()) {
        bool d = keyDown_[b.code], p = prevKeyDown_[b.code];
        return {d, d && !p, !d && p};
    }
    if (b.kind == BindingKind::Mouse && b.code < mouseDown_.size()) {
        bool d = mouseDown_[b.code], p = prevMouseDown_[b.code];
        return {d, d && !p, !d && p};
    }
    if (b.kind == BindingKind::Gamepad && b.code < padDown_.size()) {
        bool d = padDown_[b.code], p = prevPadDown_[b.code];
        return {d, d && !p, !d && p};
    }
    return {};
}

void GameWindowInput::pollGamepad(GameInput &out, float deadzone) {
    sf::Joystick::update();
    if (activeJoystick_ >= 0 && !sf::Joystick::isConnected(unsigned(activeJoystick_))) {
        activeJoystick_ = -1;
        leftTrigCal_.reset();
        rightTrigCal_.reset();
    }
    if (activeJoystick_ < 0) {
        for (unsigned i = 0; i < sf::Joystick::Count; ++i) {
            if (sf::Joystick::isConnected(i)) {
                activeJoystick_ = int(i);
                leftTrigCal_.reset();
                rightTrigCal_.reset();
                break;
            }
        }
    }
    padDown_.fill(false);
    if (activeJoystick_ < 0)
        return;

    unsigned id = unsigned(activeJoystick_);
    out.gamepadConnected = true;
    out.gamepadName = sf::Joystick::getIdentification(id).name.toAnsiString();

    unsigned btnCount = std::min(sf::Joystick::getButtonCount(id), 16u);
    for (unsigned b = 0; b < btnCount; ++b) {
        if (sf::Joystick::isButtonPressed(id, b)) {
            auto gb = mapRawJoystickButton(b);
            if (gb != GamepadButton::Count)
                padDown_[std::size_t(gb)] = true;
        }
    }

    if (sf::Joystick::hasAxis(id, sf::Joystick::PovX)) {
        float px = sf::Joystick::getAxisPosition(id, sf::Joystick::PovX);
        if (px < -40.f) padDown_[std::size_t(GamepadButton::DpadLeft)] = true;
        if (px > 40.f) padDown_[std::size_t(GamepadButton::DpadRight)] = true;
    }
    if (sf::Joystick::hasAxis(id, sf::Joystick::PovY)) {
        float py = sf::Joystick::getAxisPosition(id, sf::Joystick::PovY);
        if (py > 40.f) padDown_[std::size_t(GamepadButton::DpadUp)] = true;
        if (py < -40.f) padDown_[std::size_t(GamepadButton::DpadDown)] = true;
    }

    double lx = sf::Joystick::hasAxis(id, sf::Joystick::X)
                    ? double(sf::Joystick::getAxisPosition(id, sf::Joystick::X)) * 0.01
                    : 0.0;
    double ly = sf::Joystick::hasAxis(id, sf::Joystick::Y)
                    ? -double(sf::Joystick::getAxisPosition(id, sf::Joystick::Y)) * 0.01
                    : 0.0;
    auto moveStick = applyRadialDeadzone(lx, ly, deadzone, 1.f);
    out.gamepadMoveX = moveStick.x;
    out.gamepadMoveY = moveStick.y;

    // Right stick: prefer U/V (XInput / standard), fall back to Z/R (some HID drivers).
    bool hasUV = sf::Joystick::hasAxis(id, sf::Joystick::U) &&
                 sf::Joystick::hasAxis(id, sf::Joystick::V);
    bool hasZR = sf::Joystick::hasAxis(id, sf::Joystick::Z) &&
                 sf::Joystick::hasAxis(id, sf::Joystick::R);
    double rx = 0.0, ry = 0.0;
    if (hasUV) {
        rx = double(sf::Joystick::getAxisPosition(id, sf::Joystick::U)) * 0.01;
        ry = double(sf::Joystick::getAxisPosition(id, sf::Joystick::V)) * 0.01;
        if (hasZR) {
            out.leftTrigger = leftTrigCal_.normalize(sf::Joystick::getAxisPosition(id, sf::Joystick::Z));
            out.rightTrigger = rightTrigCal_.normalize(sf::Joystick::getAxisPosition(id, sf::Joystick::R));
        }
    } else if (hasZR) {
        rx = double(sf::Joystick::getAxisPosition(id, sf::Joystick::Z)) * 0.01;
        ry = double(sf::Joystick::getAxisPosition(id, sf::Joystick::R)) * 0.01;
    }
    auto lookStick = applyRadialDeadzone(rx, ry, deadzone, 1.6f);
    out.gamepadLookX = lookStick.x;
    out.gamepadLookY = lookStick.y;
}

WindowFrame GameWindowInput::poll(bool fps, bool uiCapturesMouse, bool uiCapturesKeyboard,
                                  bool captureNextBinding, const InputMap *bindings) {
    // Only release active FPS capture when exiting FPS or a modal/textInput/menu grabs keyboard;
    // passive HUD hover does not drop mid-turn FPS capture.
    if (!fps || uiCapturesKeyboard)
        capture(false);

    prevKeyDown_ = keyDown_;
    prevMouseDown_ = mouseDown_;
    prevPadDown_ = padDown_;

    WindowFrame frame;
    using K = sf::Keyboard;
    sf::Event event{};
    while (window.pollEvent(event)) {
        if (event.type == sf::Event::Closed)
            frame.close = true;
        if (event.type == sf::Event::LostFocus) {
            release();
            mouseDown_.fill(false);
            continue;
        }
        if (event.type == sf::Event::MouseWheelScrolled) {
            if (event.mouseWheelScroll.wheel == sf::Mouse::VerticalWheel)
                frame.game.scrollY += double(event.mouseWheelScroll.delta);
            else
                frame.game.scrollX += double(event.mouseWheelScroll.delta);
            continue;
        }
        if (event.type == sf::Event::MouseButtonPressed ||
            event.type == sf::Event::MouseButtonReleased) {
            bool down = event.type == sf::Event::MouseButtonPressed;
            auto mb = mapSfmlMouse(event.mouseButton.button);
            if (mb != MouseButton::Count)
                mouseDown_[std::size_t(mb)] = down;
            if (down && captureNextBinding && mb != MouseButton::Count) {
                frame.capturedBinding = InputBinding{mb};
                continue;
            }
            if (down && event.mouseButton.button == sf::Mouse::Left && !uiCapturesMouse) {
                if (fps)
                    capture(true);
                else
                    frame.game.fire = true;
            }
            continue;
        }
        if (event.type == sf::Event::TextEntered) {
            if (uiCapturesKeyboard && !captureNextBinding) {
                std::uint32_t u = event.text.unicode;
                if (u >= 0x20u && u <= 0x7Eu)
                    frame.textEntered.push_back(static_cast<char>(u));
            }
            continue;
        }
        if (event.type == sf::Event::JoystickButtonPressed && captureNextBinding) {
            auto gb = mapRawJoystickButton(event.joystickButton.button);
            if (gb != GamepadButton::Count)
                frame.capturedBinding = InputBinding{gb};
            continue;
        }
        if (event.type != sf::Event::KeyPressed && event.type != sf::Event::KeyReleased)
            continue;

        bool down = event.type == sf::Event::KeyPressed;
        KeyCode kc = mapSfmlKey(event.key.code);
        if (kc != KeyCode::Unknown)
            keyDown_[std::size_t(kc)] = down;

        if (down && captureNextBinding) {
            if (event.key.code == K::Escape)
                frame.cancelBinding = true;
            else if (kc != KeyCode::Unknown)
                frame.capturedBinding = InputBinding{kc};
            continue;
        }

        if (!uiCapturesKeyboard && (captured || !fps))
            keys.set(event.key.scancode, down);

        if (!down)
            continue;

        if (event.key.code == K::Escape) {
            release();
            frame.escapePressed = true;
            continue;
        }
        if (event.key.code == K::F1) {
            release();
            frame.toggleMenu = true;
            continue;
        }
        if (!uiCapturesKeyboard) {
            if (event.key.code == K::F3) {
                (event.key.shift ? frame.cycleScale : frame.toggleStats) = true;
                continue;
            }
            if (event.key.code == K::F4) {
                frame.cycleAa = true;
                continue;
            }
        }

        if (uiCapturesKeyboard) {
            const bool mod = event.key.control || event.key.system;
            if (mod && event.key.code == K::C) frame.keyCopy = true;
            else if (mod && event.key.code == K::V) frame.keyPaste = true;
            else if (mod && event.key.code == K::A) frame.keySelectAll = true;
            else if (event.key.code == K::Up) frame.navUp = true;
            else if (event.key.code == K::Down) frame.navDown = true;
            else if (event.key.code == K::Left) frame.navLeft = true;
            else if (event.key.code == K::Right) frame.navRight = true;
            else if (event.key.code == K::Enter) {
                frame.navAccept = true;
                frame.keyEnter = true;
            } else if (event.key.code == K::Space) frame.navAccept = true;
            else if (event.key.code == K::Backspace) frame.keyBackspace = true;
            else if (event.key.code == K::Delete) frame.keyDelete = true;
            else if (event.key.code == K::Tab) frame.keyTab = true;
            else if (event.key.code == K::Home) frame.keyHome = true;
            else if (event.key.code == K::End) frame.keyEnd = true;
            continue;
        }

        if (event.key.code >= K::Num1 && event.key.code <= K::Num9)
            frame.selection = unsigned(event.key.code - K::Num1);
        switch (event.key.code) {
        case K::R:
            frame.restart = true;
            break;
        case K::Space:
            frame.game.jump = captured || !fps;
            break;
        case K::E:
            frame.game.interact = true;
            break;
        case K::T:
            frame.game.epoch = true;
            break;
        case K::V:
            frame.game.cameraToggle = true;
            break;
        default:
            break;
        }
    }

    auto size = window.getSize();
    auto pointer = sf::Mouse::getPosition(window);
    frame.game.width = size.x;
    frame.game.height = size.y;
    frame.game.mouseX = pointer.x;
    frame.game.mouseY = pointer.y;
    frame.game.captured = captured;
    frame.game.mouseLeft = evalBinding(MouseButton::Left);
    frame.game.mouseRight = evalBinding(MouseButton::Right);
    frame.game.mouseMiddle = evalBinding(MouseButton::Middle);

    float deadzone = bindings ? bindings->gamepadDeadzone : 0.15f;
    float sens = bindings ? bindings->mouseSensitivity : 1.f;
    bool invertY = bindings ? bindings->invertLookY : false;
    frame.game.mouseSensitivity = sens;
    frame.game.invertLookY = invertY;

    if (window.hasFocus()) {
        pollGamepad(frame.game, deadzone);

        // Gamepad menu navigation & start button toggle.
        if (evalBinding(GamepadButton::Start).pressed && !captureNextBinding)
            frame.toggleMenu = true;
        if (uiCapturesKeyboard) {
            frame.navUp |= evalBinding(GamepadButton::DpadUp).pressed;
            frame.navDown |= evalBinding(GamepadButton::DpadDown).pressed;
            frame.navLeft |= evalBinding(GamepadButton::DpadLeft).pressed;
            frame.navRight |= evalBinding(GamepadButton::DpadRight).pressed;
            frame.navAccept |= evalBinding(GamepadButton::South).pressed;
        }

        if (bindings && !captureNextBinding) {
            for (const auto &actionName : bindings->actions()) {
                const auto *ab = bindings->find(actionName);
                if (!ab)
                    continue;
                ButtonState st = combine(combine(evalBinding(ab->primary), evalBinding(ab->secondary)),
                                         evalBinding(ab->gamepad));
                if (uiCapturesKeyboard && actionName != "Menu")
                    st = {};
                if (uiCapturesMouse && (actionName == "Fire" || actionName == "AltFire"))
                    st = {};
                frame.game.actions[actionName] = st;
            }
        }

        if (!uiCapturesKeyboard && !captureNextBinding) {
            if (bindings && (captured || !fps)) {
                Movement m;
                m.forward = double(frame.game.actionDown("MoveForward")) -
                            double(frame.game.actionDown("MoveBack"));
                m.right = double(frame.game.actionDown("MoveRight")) -
                          double(frame.game.actionDown("MoveLeft"));
                m.vertical = double(frame.game.actionDown("Jump")) -
                             double(frame.game.actionDown("Crouch"));
                m.sprint = frame.game.actionDown("Sprint");
                frame.game.movement = m;
                frame.game.jump |= frame.game.actionPressed("Jump");
                frame.game.interact |= frame.game.actionPressed("Interact");
                frame.game.epoch |= frame.game.actionPressed("Epoch");
                frame.game.cameraToggle |= frame.game.actionPressed("CameraToggle");
                if (!fps && !uiCapturesMouse)
                    frame.game.fire |= frame.game.actionPressed("Fire");
            } else {
                frame.game.movement = keys.sample();
            }

            // Blend analog gamepad left stick smoothly into Movement.
            if (frame.game.gamepadConnected) {
                frame.game.movement.forward =
                    std::clamp(frame.game.movement.forward + frame.game.gamepadMoveY, -1.0, 1.0);
                frame.game.movement.right =
                    std::clamp(frame.game.movement.right + frame.game.gamepadMoveX, -1.0, 1.0);
            }

            if (captured) {
                auto delta = mouse.consume();
                frame.game.lookX = delta.x * double(sens);
                frame.game.lookY = delta.y * double(sens) * (invertY ? -1.0 : 1.0);
            }
            if (frame.game.gamepadConnected &&
                (std::abs(frame.game.gamepadLookX) > 1e-4 ||
                 std::abs(frame.game.gamepadLookY) > 1e-4)) {
                frame.game.lookX += frame.game.gamepadLookX * 14.0 * double(sens);
                frame.game.lookY +=
                    frame.game.gamepadLookY * 14.0 * double(sens) * (invertY ? -1.0 : 1.0);
            }
        }
    }
    return frame;
}

} // namespace starta
