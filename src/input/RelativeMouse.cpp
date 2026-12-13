#include "input/RelativeMouse.hpp"
namespace sos {
RelativeMouse::~RelativeMouse() = default;

void RelativeMouse::capture(bool active) {
    if (!active) return;
    sf::Mouse::setPosition(sf::Vector2i(window.getSize() / 2u), window);
    previous = sf::Mouse::getPosition(window);
}

sf::Vector2<double> RelativeMouse::consume() {
    const auto position = sf::Mouse::getPosition(window);
    const auto delta = position - previous;
    if (delta == sf::Vector2i{}) return {};
    previous = position;
    // Keep room for unlimited turns. Rebase to the observed position after a warp.
    const sf::Vector2i size(window.getSize());
    if (position.x < 2 || position.y < 2 || position.x >= size.x - 2 || position.y >= size.y - 2) {
        sf::Mouse::setPosition(size / 2, window);
        previous = sf::Mouse::getPosition(window);
    }
    return sf::Vector2<double>(delta);
}
}
