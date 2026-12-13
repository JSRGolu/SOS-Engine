#pragma once
#include "render/FrameSize.hpp"
#include <SFML/Window/Window.hpp>
namespace sos {
/// Requests a full-resolution OpenGL drawable on high-DPI displays. SFML 2.6 always creates a
/// scaled (1x) surface on macOS; this opts its view in after creation. Window coordinates,
/// mouse positions and getSize() stay in window units. Elsewhere this is a no-op.
/// Returns whether the drawable is now allowed to exceed the window size.
bool requestHighDpi(sf::Window &, bool enabled);
/// The window framebuffer's size in physical pixels.
PixelSize drawablePixels(const sf::Window &);
} // namespace sos
