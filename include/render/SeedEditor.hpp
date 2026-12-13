#pragma once
#include "core/SeedRouter.hpp"
#include <SFML/Window/Event.hpp>
#include <string>
namespace sos {
/// Keyboard editor for the six independent hexadecimal seed values.
class SeedEditor {
    bool visible = false;
    unsigned selection = 0;
    std::string draft;

  public:
    bool open() const {
        return visible;
    }
    unsigned row() const {
        return selection;
    }
    const std::string &input() const {
        return draft;
    }
    void toggle();
    bool edit(const sf::Event &, Seeds &); // True when a new value was committed.
};
} // namespace sos
