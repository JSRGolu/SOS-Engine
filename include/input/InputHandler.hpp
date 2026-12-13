#pragma once
#include "input/MovementKeys.hpp"
#include "input/RelativeMouse.hpp"
#include "render/SeedEditor.hpp"
#include <SFML/Window.hpp>
namespace sos {
/// Platform adapter. All keyboard polling, focus and OS pointer capture live here.
class InputHandler {
    sf::Window &window;
    RelativeMouse mouse;
    MovementKeys keys;
    bool grabbed = false;
    void capture(bool);

  public:
    explicit InputHandler(sf::Window &w) : window(w), mouse(w) {}
    bool captured() const {
        return grabbed;
    }
    bool poll(CommandReceiver &, SeedEditor &, const Seeds &);
};
} // namespace sos
