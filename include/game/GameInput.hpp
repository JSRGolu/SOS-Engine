#pragma once
#include "input/Command.hpp"
#include "input/InputCode.hpp"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sos {
struct GameInput {
    Movement movement;
    bool jump = false, interact = false, fire = false, epoch = false, cameraToggle = false,
         captured = false;
    double lookX = 0, lookY = 0, mouseX = 0, mouseY = 0;
    unsigned width = 1180, height = 740;

    // Milestone 4: expanded mouse buttons, scroll wheel, gamepad axes, and named actions.
    ButtonState mouseLeft, mouseRight, mouseMiddle;
    double scrollX = 0, scrollY = 0;
    bool gamepadConnected = false;
    std::string gamepadName;
    double gamepadMoveX = 0, gamepadMoveY = 0;
    double gamepadLookX = 0, gamepadLookY = 0;
    float leftTrigger = 0.f, rightTrigger = 0.f;
    float mouseSensitivity = 1.f;
    bool invertLookY = false;
    std::unordered_map<std::string, ButtonState> actions;
    std::unordered_map<KeyCode, ButtonState> keys;

    ButtonState keyState(KeyCode k) const {
        auto it = keys.find(k);
        return it == keys.end() ? ButtonState{} : it->second;
    }
    bool keyDown(KeyCode k) const { return keyState(k).down; }
    bool keyPressed(KeyCode k) const { return keyState(k).pressed; }
    bool keyReleased(KeyCode k) const { return keyState(k).released; }

    ButtonState actionState(std::string_view name) const {
        if (auto it = actions.find(std::string(name)); it != actions.end())
            return it->second;
        for (const auto &[k, v] : actions) {
            if (k.size() == name.size() &&
                std::equal(k.begin(), k.end(), name.begin(), [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a)) ==
                           std::tolower(static_cast<unsigned char>(b));
                })) {
                return v;
            }
        }
        return {};
    }
    bool actionDown(std::string_view name) const { return actionState(name).down; }
    bool actionPressed(std::string_view name) const { return actionState(name).pressed; }
    bool actionReleased(std::string_view name) const { return actionState(name).released; }
};
} // namespace sos
