#pragma once
#include "input/Command.hpp"
#include <SFML/Window/Keyboard.hpp>
#include <bitset>

namespace sos {
/// Window-local physical keys stay held until a release, focus loss or capture change.
class MovementKeys {
    using Scan = sf::Keyboard::Scan;
    std::bitset<Scan::ScancodeCount> held;
    bool down(sf::Keyboard::Scancode key) const { return held.test(static_cast<unsigned>(key)); }

public:
    void clear() { held.reset(); }
    void set(sf::Keyboard::Scancode key, bool pressed) {
        if (key >= 0 && key < Scan::ScancodeCount) held.set(static_cast<unsigned>(key), pressed);
    }
    Movement sample() const {
        Movement m;
        m.forward = int(down(Scan::W) || down(Scan::Up)) - int(down(Scan::S) || down(Scan::Down));
        m.right = int(down(Scan::D) || down(Scan::Right)) - int(down(Scan::A) || down(Scan::Left));
        m.vertical = int(down(Scan::Space)) - int(down(Scan::C));
        m.sprint = down(Scan::LShift) || down(Scan::RShift);
        return m;
    }
};
}
