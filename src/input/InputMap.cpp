#include "input/InputMap.hpp"
#include <array>
#include <cctype>

namespace sos {
namespace {

constexpr std::array<std::pair<KeyCode, std::string_view>, 74> kKeyNames{{
    {KeyCode::A, "A"}, {KeyCode::B, "B"}, {KeyCode::C, "C"}, {KeyCode::D, "D"},
    {KeyCode::E, "E"}, {KeyCode::F, "F"}, {KeyCode::G, "G"}, {KeyCode::H, "H"},
    {KeyCode::I, "I"}, {KeyCode::J, "J"}, {KeyCode::K, "K"}, {KeyCode::L, "L"},
    {KeyCode::M, "M"}, {KeyCode::N, "N"}, {KeyCode::O, "O"}, {KeyCode::P, "P"},
    {KeyCode::Q, "Q"}, {KeyCode::R, "R"}, {KeyCode::S, "S"}, {KeyCode::T, "T"},
    {KeyCode::U, "U"}, {KeyCode::V, "V"}, {KeyCode::W, "W"}, {KeyCode::X, "X"},
    {KeyCode::Y, "Y"}, {KeyCode::Z, "Z"},
    {KeyCode::Num0, "0"}, {KeyCode::Num1, "1"}, {KeyCode::Num2, "2"}, {KeyCode::Num3, "3"},
    {KeyCode::Num4, "4"}, {KeyCode::Num5, "5"}, {KeyCode::Num6, "6"}, {KeyCode::Num7, "7"},
    {KeyCode::Num8, "8"}, {KeyCode::Num9, "9"},
    {KeyCode::Escape, "Esc"}, {KeyCode::Space, "Space"}, {KeyCode::Enter, "Enter"},
    {KeyCode::Tab, "Tab"}, {KeyCode::Backspace, "Back"}, {KeyCode::Delete, "Del"},
    {KeyCode::Up, "Up"}, {KeyCode::Down, "Down"}, {KeyCode::Left, "Left"}, {KeyCode::Right, "Right"},
    {KeyCode::LShift, "LShift"}, {KeyCode::RShift, "RShift"},
    {KeyCode::LCtrl, "LCtrl"}, {KeyCode::RCtrl, "RCtrl"},
    {KeyCode::LAlt, "LAlt"}, {KeyCode::RAlt, "RAlt"},
    {KeyCode::F1, "F1"}, {KeyCode::F2, "F2"}, {KeyCode::F3, "F3"}, {KeyCode::F4, "F4"},
    {KeyCode::F5, "F5"}, {KeyCode::F6, "F6"}, {KeyCode::F7, "F7"}, {KeyCode::F8, "F8"},
    {KeyCode::F9, "F9"}, {KeyCode::F10, "F10"}, {KeyCode::F11, "F11"}, {KeyCode::F12, "F12"},
    {KeyCode::Minus, "-"}, {KeyCode::Equal, "="},
    {KeyCode::LBracket, "["}, {KeyCode::RBracket, "]"},
    {KeyCode::Semicolon, ";"}, {KeyCode::Apostrophe, "'"},
    {KeyCode::Comma, ","}, {KeyCode::Period, "."},
    {KeyCode::Slash, "/"}, {KeyCode::Backslash, "\\"},
}};

constexpr std::array<std::pair<MouseButton, std::string_view>, 5> kMouseNames{{
    {MouseButton::Left, "LMB"},
    {MouseButton::Right, "RMB"},
    {MouseButton::Middle, "MMB"},
    {MouseButton::Extra1, "MB4"},
    {MouseButton::Extra2, "MB5"},
}};

constexpr std::array<std::pair<GamepadButton, std::string_view>, 14> kPadNames{{
    {GamepadButton::South, "Pad A"},
    {GamepadButton::East, "Pad B"},
    {GamepadButton::West, "Pad X"},
    {GamepadButton::North, "Pad Y"},
    {GamepadButton::LeftBumper, "Pad LB"},
    {GamepadButton::RightBumper, "Pad RB"},
    {GamepadButton::Back, "Pad Back"},
    {GamepadButton::Start, "Pad Start"},
    {GamepadButton::LeftStick, "Pad LS"},
    {GamepadButton::RightStick, "Pad RS"},
    {GamepadButton::DpadUp, "D-Up"},
    {GamepadButton::DpadDown, "D-Down"},
    {GamepadButton::DpadLeft, "D-Left"},
    {GamepadButton::DpadRight, "D-Right"},
}};

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

} // namespace

std::string_view keyCodeName(KeyCode k) {
    if (k == KeyCode::Grave)
        return "`";
    for (const auto &[code, name] : kKeyNames)
        if (code == k)
            return name;
    return "None";
}

KeyCode parseKeyCode(std::string_view text) {
    if (text == "`" || iequals(text, "Grave"))
        return KeyCode::Grave;
    for (const auto &[code, name] : kKeyNames)
        if (iequals(text, name))
            return code;
    return KeyCode::Unknown;
}

std::string_view mouseButtonName(MouseButton b) {
    for (const auto &[code, name] : kMouseNames)
        if (code == b)
            return name;
    return "None";
}

MouseButton parseMouseButton(std::string_view text) {
    for (const auto &[code, name] : kMouseNames)
        if (iequals(text, name))
            return code;
    return MouseButton::Count;
}

std::string_view gamepadButtonName(GamepadButton g) {
    for (const auto &[code, name] : kPadNames)
        if (code == g)
            return name;
    return "None";
}

GamepadButton parseGamepadButton(std::string_view text) {
    for (const auto &[code, name] : kPadNames)
        if (iequals(text, name))
            return code;
    return GamepadButton::Count;
}

std::string InputBinding::displayName() const {
    switch (kind) {
    case BindingKind::Key:
        return std::string(keyCodeName(static_cast<KeyCode>(code)));
    case BindingKind::Mouse:
        return std::string(mouseButtonName(static_cast<MouseButton>(code)));
    case BindingKind::Gamepad:
        return std::string(gamepadButtonName(static_cast<GamepadButton>(code)));
    case BindingKind::None:
    default:
        return "---";
    }
}

std::string InputBinding::serialize() const {
    switch (kind) {
    case BindingKind::Key:
        return "Key:" + std::string(keyCodeName(static_cast<KeyCode>(code)));
    case BindingKind::Mouse:
        return "Mouse:" + std::string(mouseButtonName(static_cast<MouseButton>(code)));
    case BindingKind::Gamepad:
        return "Pad:" + std::string(gamepadButtonName(static_cast<GamepadButton>(code)));
    case BindingKind::None:
    default:
        return "None";
    }
}

InputBinding InputBinding::parse(std::string_view text) {
    if (text.empty() || iequals(text, "None") || text == "---")
        return {};
    auto colon = text.find(':');
    if (colon == std::string_view::npos) {
        if (auto k = parseKeyCode(text); k != KeyCode::Unknown)
            return InputBinding{k};
        return {};
    }
    auto prefix = text.substr(0, colon);
    auto value = text.substr(colon + 1);
    if (iequals(prefix, "Key")) {
        auto k = parseKeyCode(value);
        return k == KeyCode::Unknown ? InputBinding{} : InputBinding{k};
    }
    if (iequals(prefix, "Mouse")) {
        auto m = parseMouseButton(value);
        return m == MouseButton::Count ? InputBinding{} : InputBinding{m};
    }
    if (iequals(prefix, "Pad")) {
        auto g = parseGamepadButton(value);
        return g == GamepadButton::Count ? InputBinding{} : InputBinding{g};
    }
    return {};
}

InputMap InputMap::defaults() {
    InputMap m;
    m.bind("MoveForward", KeyCode::W, {}, KeyCode::Up);
    m.bind("MoveBack", KeyCode::S, {}, KeyCode::Down);
    m.bind("MoveLeft", KeyCode::A, {}, KeyCode::Left);
    m.bind("MoveRight", KeyCode::D, {}, KeyCode::Right);
    m.bind("Jump", KeyCode::Space, GamepadButton::South);
    m.bind("Sprint", KeyCode::LShift, GamepadButton::LeftStick, KeyCode::RShift);
    m.bind("Crouch", KeyCode::C, GamepadButton::East, KeyCode::LCtrl);
    m.bind("Interact", KeyCode::E, GamepadButton::West);
    m.bind("Fire", MouseButton::Left, GamepadButton::RightBumper);
    m.bind("AltFire", MouseButton::Right, GamepadButton::LeftBumper);
    m.bind("Epoch", KeyCode::T, GamepadButton::North);
    m.bind("CameraToggle", KeyCode::V, GamepadButton::Back);
    m.bind("Menu", KeyCode::Escape, GamepadButton::Start, KeyCode::F1);
    return m;
}

void InputMap::bind(std::string action, InputBinding primary, InputBinding gamepad,
                    InputBinding secondary) {
    if (map.find(action) == map.end())
        order.push_back(action);
    map[std::move(action)] = ActionBindings{primary, secondary, gamepad};
}

void InputMap::rebind(std::string_view action, int slot, InputBinding binding) {
    auto it = map.find(std::string(action));
    if (it == map.end() || slot < 0 || slot > 2)
        return;
    it->second.slot(slot) = binding;
}

void InputMap::clearSlot(std::string_view action, int slot) {
    rebind(action, slot, {});
}

const ActionBindings *InputMap::find(std::string_view action) const {
    auto it = map.find(std::string(action));
    return it == map.end() ? nullptr : &it->second;
}

std::string InputMap::findConflict(InputBinding binding, std::string_view ignoreAction) const {
    if (binding.empty())
        return {};
    for (const auto &name : order) {
        if (name == ignoreAction)
            continue;
        const auto &b = map.at(name);
        if (b.primary == binding || b.secondary == binding || b.gamepad == binding)
            return name;
    }
    return {};
}

} // namespace sos
