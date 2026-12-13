#pragma once
#include <SFML/Window.hpp>

namespace sos {
/// A captured window consumes mouse displacement once; an idle frame returns zero.
class RelativeMouse {
public:
    explicit RelativeMouse(sf::Window& w) : window(w) {}
    ~RelativeMouse();
    RelativeMouse(const RelativeMouse&) = delete;
    RelativeMouse& operator=(const RelativeMouse&) = delete;
    void capture(bool active);
    sf::Vector2<double> consume();

private:
    sf::Window& window;
#ifdef __APPLE__
    void* monitor = nullptr;
    sf::Vector2<double> pending{};
#else
    sf::Vector2i previous{};
#endif
};
}
