#pragma once
#include "input/InputCode.hpp"
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sos {

struct ActionBindings {
    InputBinding primary;
    InputBinding secondary;
    InputBinding gamepad;

    InputBinding &slot(int index) {
        return index == 0 ? primary : (index == 1 ? secondary : gamepad);
    }
    const InputBinding &slot(int index) const {
        return index == 0 ? primary : (index == 1 ? secondary : gamepad);
    }
};

/// Rebindable action-to-input mapping plus control preferences (pure SosCore).
class InputMap {
    std::vector<std::string> order;
    std::unordered_map<std::string, ActionBindings> map;

  public:
    float mouseSensitivity = 1.f;
    bool invertLookY = false;
    float gamepadDeadzone = 0.15f;

    static InputMap defaults();

    void bind(std::string action, InputBinding primary, InputBinding gamepad = {},
              InputBinding secondary = {});
    void rebind(std::string_view action, int slot, InputBinding binding);
    void clearSlot(std::string_view action, int slot);
    const ActionBindings *find(std::string_view action) const;
    std::string findConflict(InputBinding binding, std::string_view ignoreAction = {}) const;
    const std::vector<std::string> &actions() const { return order; }
    void resetDefaults() { *this = defaults(); }
};

} // namespace sos
