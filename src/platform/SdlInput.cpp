#include "platform/SdlInput.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace sos {
namespace {

KeyCode mapScancode(SDL_Scancode sc) {
    switch (sc) {
    case SDL_SCANCODE_A: return KeyCode::A;
    case SDL_SCANCODE_B: return KeyCode::B;
    case SDL_SCANCODE_C: return KeyCode::C;
    case SDL_SCANCODE_D: return KeyCode::D;
    case SDL_SCANCODE_E: return KeyCode::E;
    case SDL_SCANCODE_F: return KeyCode::F;
    case SDL_SCANCODE_G: return KeyCode::G;
    case SDL_SCANCODE_H: return KeyCode::H;
    case SDL_SCANCODE_I: return KeyCode::I;
    case SDL_SCANCODE_J: return KeyCode::J;
    case SDL_SCANCODE_K: return KeyCode::K;
    case SDL_SCANCODE_L: return KeyCode::L;
    case SDL_SCANCODE_M: return KeyCode::M;
    case SDL_SCANCODE_N: return KeyCode::N;
    case SDL_SCANCODE_O: return KeyCode::O;
    case SDL_SCANCODE_P: return KeyCode::P;
    case SDL_SCANCODE_Q: return KeyCode::Q;
    case SDL_SCANCODE_R: return KeyCode::R;
    case SDL_SCANCODE_S: return KeyCode::S;
    case SDL_SCANCODE_T: return KeyCode::T;
    case SDL_SCANCODE_U: return KeyCode::U;
    case SDL_SCANCODE_V: return KeyCode::V;
    case SDL_SCANCODE_W: return KeyCode::W;
    case SDL_SCANCODE_X: return KeyCode::X;
    case SDL_SCANCODE_Y: return KeyCode::Y;
    case SDL_SCANCODE_Z: return KeyCode::Z;
    case SDL_SCANCODE_0: return KeyCode::Num0;
    case SDL_SCANCODE_1: return KeyCode::Num1;
    case SDL_SCANCODE_2: return KeyCode::Num2;
    case SDL_SCANCODE_3: return KeyCode::Num3;
    case SDL_SCANCODE_4: return KeyCode::Num4;
    case SDL_SCANCODE_5: return KeyCode::Num5;
    case SDL_SCANCODE_6: return KeyCode::Num6;
    case SDL_SCANCODE_7: return KeyCode::Num7;
    case SDL_SCANCODE_8: return KeyCode::Num8;
    case SDL_SCANCODE_9: return KeyCode::Num9;
    case SDL_SCANCODE_ESCAPE: return KeyCode::Escape;
    case SDL_SCANCODE_SPACE: return KeyCode::Space;
    case SDL_SCANCODE_RETURN: return KeyCode::Enter;
    case SDL_SCANCODE_TAB: return KeyCode::Tab;
    case SDL_SCANCODE_BACKSPACE: return KeyCode::Backspace;
    case SDL_SCANCODE_DELETE: return KeyCode::Delete;
    case SDL_SCANCODE_UP: return KeyCode::Up;
    case SDL_SCANCODE_DOWN: return KeyCode::Down;
    case SDL_SCANCODE_LEFT: return KeyCode::Left;
    case SDL_SCANCODE_RIGHT: return KeyCode::Right;
    case SDL_SCANCODE_LSHIFT: return KeyCode::LShift;
    case SDL_SCANCODE_RSHIFT: return KeyCode::RShift;
    case SDL_SCANCODE_LCTRL: return KeyCode::LCtrl;
    case SDL_SCANCODE_RCTRL: return KeyCode::RCtrl;
    case SDL_SCANCODE_LALT: return KeyCode::LAlt;
    case SDL_SCANCODE_RALT: return KeyCode::RAlt;
    case SDL_SCANCODE_F1: return KeyCode::F1;
    case SDL_SCANCODE_F2: return KeyCode::F2;
    case SDL_SCANCODE_F3: return KeyCode::F3;
    case SDL_SCANCODE_F4: return KeyCode::F4;
    case SDL_SCANCODE_F5: return KeyCode::F5;
    case SDL_SCANCODE_F6: return KeyCode::F6;
    case SDL_SCANCODE_F7: return KeyCode::F7;
    case SDL_SCANCODE_F8: return KeyCode::F8;
    case SDL_SCANCODE_F9: return KeyCode::F9;
    case SDL_SCANCODE_F10: return KeyCode::F10;
    case SDL_SCANCODE_F11: return KeyCode::F11;
    case SDL_SCANCODE_F12: return KeyCode::F12;
    case SDL_SCANCODE_MINUS: return KeyCode::Minus;
    case SDL_SCANCODE_EQUALS: return KeyCode::Equal;
    case SDL_SCANCODE_LEFTBRACKET: return KeyCode::LBracket;
    case SDL_SCANCODE_RIGHTBRACKET: return KeyCode::RBracket;
    case SDL_SCANCODE_SEMICOLON: return KeyCode::Semicolon;
    case SDL_SCANCODE_APOSTROPHE: return KeyCode::Apostrophe;
    case SDL_SCANCODE_COMMA: return KeyCode::Comma;
    case SDL_SCANCODE_PERIOD: return KeyCode::Period;
    case SDL_SCANCODE_SLASH: return KeyCode::Slash;
    case SDL_SCANCODE_BACKSLASH: return KeyCode::Backslash;
    case SDL_SCANCODE_GRAVE: return KeyCode::Grave;
    default: return KeyCode::Unknown;
    }
}

MouseButton mapMouseButton(Uint8 btn) {
    switch (btn) {
    case SDL_BUTTON_LEFT: return MouseButton::Left;
    case SDL_BUTTON_RIGHT: return MouseButton::Right;
    case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
    case SDL_BUTTON_X1: return MouseButton::Extra1;
    case SDL_BUTTON_X2: return MouseButton::Extra2;
    default: return MouseButton::Count;
    }
}

GamepadButton mapGamepadButton(SDL_GamepadButton b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return GamepadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST: return GamepadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST: return GamepadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH: return GamepadButton::North;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return GamepadButton::LeftBumper;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return GamepadButton::RightBumper;
    case SDL_GAMEPAD_BUTTON_BACK: return GamepadButton::Back;
    case SDL_GAMEPAD_BUTTON_START: return GamepadButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return GamepadButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return GamepadButton::RightStick;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return GamepadButton::DpadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return GamepadButton::DpadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return GamepadButton::DpadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return GamepadButton::DpadRight;
    default: return GamepadButton::Count;
    }
}

} // namespace

SdlInput::SdlInput(SdlWindow &window) : window_(window) { openFirstGamepad(); }

SdlInput::~SdlInput() {
    if (textInputActive_ && window_.handle())
        SDL_StopTextInput(window_.handle());
    if (gamepad_) {
        SDL_CloseGamepad(gamepad_);
        gamepad_ = nullptr;
    }
}

void SdlInput::openFirstGamepad() {
    if (gamepad_)
        return;
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    if (ids) {
        if (count > 0)
            gamepad_ = SDL_OpenGamepad(ids[0]);
        SDL_free(ids);
    }
}

void SdlInput::releaseMouse() {
    window_.setRelativeMouseMode(false);
    window_.setCursorVisible(true);
}

std::optional<InputBinding> SdlInput::captureNextBinding() {
    auto out = lastCapturedBinding_;
    lastCapturedBinding_.reset();
    return out;
}

bool SdlInput::bindingDown(const InputBinding &b) const {
    if (b.kind == BindingKind::Key && b.code < keys_.size())
        return keys_[b.code];
    if (b.kind == BindingKind::Mouse && b.code < mouseBtns_.size())
        return mouseBtns_[b.code];
    if (b.kind == BindingKind::Gamepad && b.code < padBtns_.size())
        return padBtns_[b.code];
    return false;
}

bool SdlInput::bindingPressed(const InputBinding &b) const {
    if (b.kind == BindingKind::Key && b.code < keysPressed_.size())
        return keysPressed_[b.code] || (keys_[b.code] && !prevKeys_[b.code]);
    if (b.kind == BindingKind::Mouse && b.code < mousePressed_.size())
        return mousePressed_[b.code] || (mouseBtns_[b.code] && !prevMouseBtns_[b.code]);
    if (b.kind == BindingKind::Gamepad && b.code < padPressed_.size())
        return padPressed_[b.code] || (padBtns_[b.code] && !prevPadBtns_[b.code]);
    return false;
}

bool SdlInput::bindingReleased(const InputBinding &b) const {
    if (b.kind == BindingKind::Key && b.code < keysReleased_.size())
        return keysReleased_[b.code] || (!keys_[b.code] && prevKeys_[b.code]);
    if (b.kind == BindingKind::Mouse && b.code < mouseReleased_.size())
        return mouseReleased_[b.code] || (!mouseBtns_[b.code] && prevMouseBtns_[b.code]);
    if (b.kind == BindingKind::Gamepad && b.code < padReleased_.size())
        return padReleased_[b.code] || (!padBtns_[b.code] && prevPadBtns_[b.code]);
    return false;
}

SdlFrameEvents SdlInput::poll(float dt, bool captureMouse, bool uiMouse, bool uiKeyboard,
                              const InputMap *bindings, bool captureBinding) {
    prevKeys_ = keys_;
    prevMouseBtns_ = mouseBtns_;
    prevPadBtns_ = padBtns_;
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mousePressed_.fill(false);
    mouseReleased_.fill(false);
    padPressed_.fill(false);
    padReleased_.fill(false);
    lastCapturedBinding_.reset();

    SdlFrameEvents out{};
    out.ui.dt = dt;
    auto wsz = window_.windowSize();
    out.ui.windowWidth = float(wsz.x);
    out.ui.windowHeight = float(wsz.y);
    out.game.width = wsz.x;
    out.game.height = wsz.y;
    out.ui.onSetClipboard = [this](std::string_view t) { window_.setClipboardText(t); };

    if (uiKeyboard && !textInputActive_ && window_.handle()) {
        SDL_StartTextInput(window_.handle());
        textInputActive_ = true;
    } else if (!uiKeyboard && textInputActive_ && window_.handle()) {
        SDL_StopTextInput(window_.handle());
        textInputActive_ = false;
    }

    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            out.quitRequested = true;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            out.resized = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            out.focusLost = true;
            keys_.fill(false);
            mouseBtns_.fill(false);
            padBtns_.fill(false);
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            openFirstGamepad();
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad_ && SDL_GetGamepadID(gamepad_) == ev.gdevice.which) {
                SDL_CloseGamepad(gamepad_);
                gamepad_ = nullptr;
                openFirstGamepad();
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            auto gb = mapGamepadButton(SDL_GamepadButton(ev.gbutton.button));
            if (gb != GamepadButton::Count) {
                auto idx = std::size_t(gb);
                if (!padBtns_[idx])
                    padPressed_[idx] = true;
                padBtns_[idx] = true;
                if (captureBinding && !out.capturedBinding) {
                    out.capturedBinding = InputBinding{gb};
                    lastCapturedBinding_ = out.capturedBinding;
                }
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            auto gb = mapGamepadButton(SDL_GamepadButton(ev.gbutton.button));
            if (gb != GamepadButton::Count) {
                auto idx = std::size_t(gb);
                if (padBtns_[idx])
                    padReleased_[idx] = true;
                padBtns_[idx] = false;
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            out.ui.mouseX = ev.motion.x;
            out.ui.mouseY = ev.motion.y;
            if (captureMouse && !uiMouse) {
                out.game.lookX += double(ev.motion.xrel);
                out.game.lookY += double(ev.motion.yrel);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            out.ui.scrollY += ev.wheel.y;
            out.game.scrollX += double(ev.wheel.x);
            out.game.scrollY += double(ev.wheel.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            auto mb = mapMouseButton(ev.button.button);
            if (mb == MouseButton::Count)
                break;
            auto idx = std::size_t(mb);
            if (!mouseBtns_[idx])
                mousePressed_[idx] = true;
            mouseBtns_[idx] = true;
            if (captureBinding && !out.capturedBinding) {
                out.capturedBinding = InputBinding{mb};
                lastCapturedBinding_ = out.capturedBinding;
            }
            if (mb == MouseButton::Left) {
                std::uint64_t now = SDL_GetTicks();
                if (now - lastClickMs_ <= 350 &&
                    std::abs(ev.button.x - lastClickX_) < 6.f &&
                    std::abs(ev.button.y - lastClickY_) < 6.f) {
                    out.ui.mouseDoubleClick = true;
                }
                lastClickMs_ = now;
                lastClickX_ = ev.button.x;
                lastClickY_ = ev.button.y;
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            auto mb = mapMouseButton(ev.button.button);
            if (mb == MouseButton::Count)
                break;
            auto idx = std::size_t(mb);
            if (mouseBtns_[idx])
                mouseReleased_[idx] = true;
            mouseBtns_[idx] = false;
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            if (ev.text.text && !captureBinding)
                out.ui.textEntered += ev.text.text;
            break;
        case SDL_EVENT_KEY_DOWN: {
            KeyCode kc = mapScancode(ev.key.scancode);
            if (kc != KeyCode::Unknown) {
                auto idx = std::size_t(kc);
                if (!ev.key.repeat && !keys_[idx])
                    keysPressed_[idx] = true;
                keys_[idx] = true;
            }
            if (captureBinding) {
                if (!ev.key.repeat) {
                    if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                        out.escapePressed = true;
                        out.ui.keyEscape = true;
                    } else if (kc != KeyCode::Unknown && !out.capturedBinding) {
                        out.capturedBinding = InputBinding{kc};
                        lastCapturedBinding_ = out.capturedBinding;
                    }
                }
                break;
            }
            const bool ctrl = (ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
            const bool shift = (ev.key.mod & SDL_KMOD_SHIFT) != 0;
            const bool isRepeat = ev.key.repeat;
            if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                if (!isRepeat) {
                    out.escapePressed = true;
                    out.ui.keyEscape = true;
                }
            } else if (ev.key.scancode == SDL_SCANCODE_F1) {
                if (!isRepeat)
                    out.toggleMenu = true;
            } else if (ev.key.scancode == SDL_SCANCODE_F3) {
                if (!isRepeat) {
                    if (shift) out.cycleScale = true;
                    else out.toggleStats = true;
                }
            } else if (ev.key.scancode == SDL_SCANCODE_F4) {
                if (!isRepeat)
                    out.cycleAa = true;
            } else if (ev.key.scancode == SDL_SCANCODE_BACKSPACE) out.ui.keyBackspace = true;
            else if (ev.key.scancode == SDL_SCANCODE_DELETE) out.ui.keyDelete = true;
            else if (ev.key.scancode == SDL_SCANCODE_RETURN) {
                out.ui.keyEnter = true;
                if (!isRepeat)
                    out.ui.navAccept = true;
            }
            else if (ev.key.scancode == SDL_SCANCODE_TAB) out.ui.keyTab = true;
            else if (ev.key.scancode == SDL_SCANCODE_HOME) out.ui.keyHome = true;
            else if (ev.key.scancode == SDL_SCANCODE_END) out.ui.keyEnd = true;
            else if (ev.key.scancode == SDL_SCANCODE_UP) out.ui.navUp = true;
            else if (ev.key.scancode == SDL_SCANCODE_DOWN) out.ui.navDown = true;
            else if (ev.key.scancode == SDL_SCANCODE_LEFT) out.ui.navLeft = true;
            else if (ev.key.scancode == SDL_SCANCODE_RIGHT) out.ui.navRight = true;
            else if (ctrl && ev.key.scancode == SDL_SCANCODE_C) out.ui.keyCopy = true;
            else if (ctrl && ev.key.scancode == SDL_SCANCODE_V) {
                out.ui.keyPaste = true;
                out.ui.clipboardText = window_.clipboardText();
            } else if (ctrl && ev.key.scancode == SDL_SCANCODE_A) {
                out.ui.keySelectAll = true;
            } else if (!uiKeyboard && !isRepeat) {
                if (ev.key.scancode == SDL_SCANCODE_R) out.restart = true;
                if (ev.key.scancode >= SDL_SCANCODE_1 && ev.key.scancode <= SDL_SCANCODE_9)
                    out.selection = std::size_t(ev.key.scancode - SDL_SCANCODE_1);
            }
            break;
        }
        case SDL_EVENT_KEY_UP: {
            KeyCode kc = mapScancode(ev.key.scancode);
            if (kc != KeyCode::Unknown) {
                auto idx = std::size_t(kc);
                if (keys_[idx])
                    keysReleased_[idx] = true;
                keys_[idx] = false;
            }
            break;
        }
        default:
            break;
        }
    }

    float mx = 0.f, my = 0.f;
    SDL_GetMouseState(&mx, &my);
    out.ui.mouseX = mx;
    out.ui.mouseY = my;
    out.game.mouseX = double(mx);
    out.game.mouseY = double(my);

    out.ui.modShift = keys_[std::size_t(KeyCode::LShift)] || keys_[std::size_t(KeyCode::RShift)];
    out.ui.modCtrl = keys_[std::size_t(KeyCode::LCtrl)] || keys_[std::size_t(KeyCode::RCtrl)];
    out.ui.modAlt = keys_[std::size_t(KeyCode::LAlt)] || keys_[std::size_t(KeyCode::RAlt)];

    const auto lmb = std::size_t(MouseButton::Left);
    const auto rmb = std::size_t(MouseButton::Right);
    const auto mmb = std::size_t(MouseButton::Middle);
    out.ui.mouseDown = mouseBtns_[lmb];
    out.ui.mousePressed = mousePressed_[lmb] || (out.ui.mouseDown && !prevMouseBtns_[lmb]);
    out.ui.mouseReleased = mouseReleased_[lmb] || (!out.ui.mouseDown && prevMouseBtns_[lmb]);
    out.ui.mouseRightDown = mouseBtns_[rmb];
    out.ui.mouseRightPressed = mousePressed_[rmb] || (out.ui.mouseRightDown && !prevMouseBtns_[rmb]);
    out.ui.mouseRightReleased =
        mouseReleased_[rmb] || (!out.ui.mouseRightDown && prevMouseBtns_[rmb]);

    out.game.mouseLeft = {out.ui.mouseDown, out.ui.mousePressed, out.ui.mouseReleased};
    out.game.mouseRight = {out.ui.mouseRightDown, out.ui.mouseRightPressed,
                           out.ui.mouseRightReleased};
    bool mid = mouseBtns_[mmb];
    bool pMid = prevMouseBtns_[mmb];
    out.game.mouseMiddle = {mid, mousePressed_[mmb] || (mid && !pMid),
                            mouseReleased_[mmb] || (!mid && pMid)};

    if (gamepad_) {
        out.game.gamepadConnected = true;
        if (const char *nm = SDL_GetGamepadName(gamepad_))
            out.game.gamepadName = nm;
        for (int sb = 0; sb < SDL_GAMEPAD_BUTTON_COUNT; ++sb) {
            auto gb = mapGamepadButton(SDL_GamepadButton(sb));
            if (gb == GamepadButton::Count)
                continue;
            const auto idx = std::size_t(gb);
            const bool down = SDL_GetGamepadButton(gamepad_, SDL_GamepadButton(sb));
            if (down && !prevPadBtns_[idx])
                padPressed_[idx] = true;
            else if (!down && prevPadBtns_[idx])
                padReleased_[idx] = true;
            padBtns_[idx] = down;
            if (captureBinding && !out.capturedBinding && padPressed_[idx]) {
                out.capturedBinding = InputBinding{gb};
                lastCapturedBinding_ = out.capturedBinding;
            }
        }
        float dz = bindings ? bindings->gamepadDeadzone : 0.15f;
        double lx = double(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFTX)) / 32767.0;
        double ly = double(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFTY)) / 32767.0;
        auto ls = applyRadialDeadzone(lx, -ly, dz);
        out.game.gamepadMoveX = ls.x;
        out.game.gamepadMoveY = ls.y;

        double rx = double(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHTX)) / 32767.0;
        double ry = double(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHTY)) / 32767.0;
        auto rs = applyRadialDeadzone(rx, ry, dz);
        out.game.gamepadLookX = rs.x;
        out.game.gamepadLookY = rs.y;

        out.game.leftTrigger =
            std::clamp(float(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)) / 32767.f,
                       0.f, 1.f);
        out.game.rightTrigger = std::clamp(
            float(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) / 32767.f, 0.f,
            1.f);

        if (!captureBinding) {
            if (padPressed_[std::size_t(GamepadButton::Start)])
                out.toggleMenu = true;
            if (padPressed_[std::size_t(GamepadButton::DpadUp)])
                out.ui.navUp = true;
            if (padPressed_[std::size_t(GamepadButton::DpadDown)])
                out.ui.navDown = true;
            if (padPressed_[std::size_t(GamepadButton::DpadLeft)])
                out.ui.navLeft = true;
            if (padPressed_[std::size_t(GamepadButton::DpadRight)])
                out.ui.navRight = true;

            const int sx = (ls.x > 0.55) ? 1 : ((ls.x < -0.55) ? -1 : 0);
            const int sy = (ls.y > 0.55) ? 1 : ((ls.y < -0.55) ? -1 : 0);
            if (sx == -1 && prevPadNavX_ != -1)
                out.ui.navLeft = true;
            if (sx == 1 && prevPadNavX_ != 1)
                out.ui.navRight = true;
            if (sy == 1 && prevPadNavY_ != 1)
                out.ui.navUp = true;
            if (sy == -1 && prevPadNavY_ != -1)
                out.ui.navDown = true;
            prevPadNavX_ = sx;
            prevPadNavY_ = sy;

            if (uiKeyboard || uiMouse) {
                if (padPressed_[std::size_t(GamepadButton::South)])
                    out.ui.navAccept = true;
                if (padPressed_[std::size_t(GamepadButton::East)]) {
                    out.ui.keyEscape = true;
                    out.escapePressed = true;
                }
            }
        }
    } else {
        prevPadNavX_ = 0;
        prevPadNavY_ = 0;
    }

    const float sens = bindings ? bindings->mouseSensitivity : 1.f;
    const bool invY = bindings ? bindings->invertLookY : false;
    out.game.mouseSensitivity = sens;
    out.game.invertLookY = invY;
    if (captureMouse && !uiMouse) {
        out.game.lookX *= double(sens);
        out.game.lookY *= double(sens) * (invY ? -1.0 : 1.0);
    }
    if (!uiKeyboard && gamepad_) {
        out.game.lookX += out.game.gamepadLookX * double(dt) * 180.0 * double(sens);
        out.game.lookY +=
            out.game.gamepadLookY * double(dt) * 180.0 * double(sens) * (invY ? -1.0 : 1.0);
    }

    if (!uiKeyboard) {
        for (std::size_t i = 1; i < std::size_t(KeyCode::Count); ++i) {
            const bool d = keys_[i];
            const bool p = keysPressed_[i] || (keys_[i] && !prevKeys_[i]);
            const bool r = keysReleased_[i] || (!keys_[i] && prevKeys_[i]);
            if (d || p || r)
                out.game.keys[static_cast<KeyCode>(i)] = ButtonState{d, p, r};
        }
        if (bindings) {
            for (const auto &act : bindings->actions()) {
                if (const auto *ab = bindings->find(act)) {
                    bool d = bindingDown(ab->primary) || bindingDown(ab->secondary) ||
                             bindingDown(ab->gamepad);
                    bool p = bindingPressed(ab->primary) || bindingPressed(ab->secondary) ||
                             bindingPressed(ab->gamepad);
                    bool r = bindingReleased(ab->primary) || bindingReleased(ab->secondary) ||
                             bindingReleased(ab->gamepad);
                    out.game.actions[act] = {d, p, r};
                }
            }
            auto actDown = [&](std::string_view name, KeyCode fb1,
                               KeyCode fb2 = KeyCode::Unknown) -> bool {
                if (bindings->find(name))
                    return out.game.actionDown(name);
                return keyDown(fb1) || (fb2 != KeyCode::Unknown && keyDown(fb2));
            };
            auto actPressed = [&](std::string_view name, KeyCode fb) -> bool {
                if (bindings->find(name))
                    return out.game.actionPressed(name);
                return keyPressed(fb);
            };
            out.game.movement.forward =
                (actDown("MoveForward", KeyCode::W, KeyCode::Up) ? 1.0 : 0.0) -
                (actDown("MoveBack", KeyCode::S, KeyCode::Down) ? 1.0 : 0.0);
            out.game.movement.right =
                (actDown("MoveRight", KeyCode::D, KeyCode::Right) ? 1.0 : 0.0) -
                (actDown("MoveLeft", KeyCode::A, KeyCode::Left) ? 1.0 : 0.0);
            out.game.movement.sprint = actDown("Sprint", KeyCode::LShift, KeyCode::RShift);
            out.game.jump = actPressed("Jump", KeyCode::Space);
            out.game.interact = actPressed("Interact", KeyCode::E);
            out.game.fire =
                !uiMouse &&
                (bindings->find("Fire") ? out.game.actionPressed("Fire") : out.ui.mousePressed);
            out.game.epoch = actPressed("Epoch", KeyCode::T);
            out.game.cameraToggle = actPressed("CameraToggle", KeyCode::V);
        } else {
            out.game.movement.forward =
                (keys_[std::size_t(KeyCode::W)] || keys_[std::size_t(KeyCode::Up)] ? 1.0 : 0.0) -
                (keys_[std::size_t(KeyCode::S)] || keys_[std::size_t(KeyCode::Down)] ? 1.0 : 0.0);
            out.game.movement.right =
                (keys_[std::size_t(KeyCode::D)] || keys_[std::size_t(KeyCode::Right)] ? 1.0 : 0.0) -
                (keys_[std::size_t(KeyCode::A)] || keys_[std::size_t(KeyCode::Left)] ? 1.0 : 0.0);
            out.game.movement.sprint = out.ui.modShift;
            out.game.jump = keyPressed(KeyCode::Space);
            out.game.interact = keyPressed(KeyCode::E);
            out.game.fire = !uiMouse && out.ui.mousePressed;
            out.game.epoch = keyPressed(KeyCode::T);
            out.game.cameraToggle = keyPressed(KeyCode::V);
        }
    }

    bool relNow = captureMouse && !uiMouse;
    out.game.captured = relNow;
    window_.setRelativeMouseMode(relNow);
    return out;
}

} // namespace sos
