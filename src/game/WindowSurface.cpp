#include "game/WindowSurface.hpp"
namespace sos {
// SFML 2.6 reports framebuffer pixels as the window size on Windows and X11.
bool requestHighDpi(sf::Window &, bool) { return false; }
PixelSize drawablePixels(const sf::Window &window) {
    auto size = window.getSize();
    return {size.x, size.y};
}
} // namespace sos
