#pragma once
#include "input/Command.hpp"
#include "input/InputCode.hpp"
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

    ButtonState actionState(std::string_view name) const {
        auto it = actions.find(std::string(name));
        return it == actions.end() ? ButtonState{} : it->second;
    }
    bool actionDown(std::string_view name) const { return actionState(name).down; }
    bool actionPressed(std::string_view name) const { return actionState(name).pressed; }
    bool actionReleased(std::string_view name) const { return actionState(name).released; }
};
} // namespace sos
