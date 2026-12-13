#include "game/WindowSurface.hpp"
#import <AppKit/AppKit.h>
#include <cmath>
namespace sos {
namespace {
NSOpenGLView *glView(const sf::Window &window) {
    NSWindow *native = (NSWindow *)window.getSystemHandle();
    NSView *view = [native contentView];
    // Fullscreen windows wrap the OpenGL view in a container view.
    if (![view isKindOfClass:[NSOpenGLView class]])
        for (NSView *child in view.subviews)
            if ([child isKindOfClass:[NSOpenGLView class]])
                return (NSOpenGLView *)child;
    return [view isKindOfClass:[NSOpenGLView class]] ? (NSOpenGLView *)view : nil;
}
} // namespace
bool requestHighDpi(sf::Window &window, bool enabled) {
    NSOpenGLView *view = glView(window);
    if (!view)
        return false;
    [view setWantsBestResolutionOpenGLSurface:enabled ? YES : NO];
    // Reattach the drawable so the context picks up the new backing size.
    [[NSOpenGLContext currentContext] update];
    return enabled;
}
PixelSize drawablePixels(const sf::Window &window) {
    auto size = window.getSize();
    NSOpenGLView *view = glView(window);
    if (!view || ![view wantsBestResolutionOpenGLSurface])
        return {size.x, size.y};
    NSRect backing = [view convertRectToBacking:[view bounds]];
    return {unsigned(std::lround(backing.size.width)), unsigned(std::lround(backing.size.height))};
}
} // namespace sos
