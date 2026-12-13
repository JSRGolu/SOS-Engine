#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace sos {

/// Engine-owned keyboard key identifiers (independent of SFML so SosCore stays headless).
enum class KeyCode : std::uint16_t {
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Escape, Space, Enter, Tab, Backspace, Delete,
    Up, Down, Left, Right,
    LShift, RShift, LCtrl, RCtrl, LAlt, RAlt,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Minus, Equal, LBracket, RBracket, Semicolon, Apostrophe,
    Comma, Period, Slash, Backslash, Grave,
    Count
};

enum class MouseButton : std::uint8_t {
    Left = 0,
    Right,
    Middle,
    Extra1,
    Extra2,
    Count
};

enum class GamepadButton : std::uint8_t {
    South = 0,   // Xbox A / DualSense Cross
    East,        // Xbox B / DualSense Circle
    West,        // Xbox X / DualSense Square
    North,       // Xbox Y / DualSense Triangle
    LeftBumper,
    RightBumper,
    Back,
    Start,
    LeftStick,
    RightStick,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};

enum class BindingKind : std::uint8_t {
    None = 0,
    Key,
    Mouse,
    Gamepad
};

struct InputBinding {
    BindingKind kind = BindingKind::None;
    std::uint16_t code = 0;

    constexpr InputBinding() = default;
    constexpr InputBinding(KeyCode k)
        : kind(k == KeyCode::Unknown ? BindingKind::None : BindingKind::Key),
          code(static_cast<std::uint16_t>(k)) {}
    constexpr InputBinding(MouseButton b)
        : kind(BindingKind::Mouse), code(static_cast<std::uint16_t>(b)) {}
    constexpr InputBinding(GamepadButton g)
        : kind(BindingKind::Gamepad), code(static_cast<std::uint16_t>(g)) {}

    constexpr bool empty() const { return kind == BindingKind::None; }
    constexpr bool operator==(const InputBinding &) const = default;

    std::string displayName() const;
    std::string serialize() const;
    static InputBinding parse(std::string_view text);
};

struct ButtonState {
    bool down = false;
    bool pressed = false;
    bool released = false;
};

struct Stick2D {
    double x = 0.0;
    double y = 0.0;
};

/// Applies an isotropic scaled radial deadzone and optional response curve to a raw [-1, 1] stick.
inline Stick2D applyRadialDeadzone(double rawX, double rawY, float deadzone, float exponent = 1.f) {
    float dz = std::clamp(deadzone, 0.f, 0.9f);
    double mag = std::hypot(rawX, rawY);
    if (mag <= double(dz) || mag < 1e-9)
        return {0.0, 0.0};
    double clamped = std::min(mag, 1.0);
    double scaled = (clamped - double(dz)) / (1.0 - double(dz));
    if (exponent != 1.f && scaled > 0.0)
        scaled = std::pow(scaled, double(exponent));
    double invMag = 1.0 / mag;
    return {rawX * invMag * scaled, rawY * invMag * scaled};
}

/// Normalizes SFML joystick trigger axes across XInput (0..100) and macOS/Linux HID (-100..+100).
struct TriggerCalibrator {
    bool initialized = false;
    bool bipolar = false;

    void reset() {
        initialized = false;
        bipolar = false;
    }

    float normalize(float rawSfmlAxis) {
        if (!initialized) {
            initialized = true;
            if (rawSfmlAxis < -20.f)
                bipolar = true;
        } else if (rawSfmlAxis < -20.f) {
            bipolar = true;
        }
        float norm = bipolar ? (rawSfmlAxis + 100.f) * 0.005f : rawSfmlAxis * 0.01f;
        return std::clamp(norm, 0.f, 1.f);
    }
};

std::string_view keyCodeName(KeyCode);
KeyCode parseKeyCode(std::string_view);
std::string_view mouseButtonName(MouseButton);
MouseButton parseMouseButton(std::string_view);
std::string_view gamepadButtonName(GamepadButton);
GamepadButton parseGamepadButton(std::string_view);

} // namespace sos
