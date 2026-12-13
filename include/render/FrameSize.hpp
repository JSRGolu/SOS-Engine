#pragma once
#include <algorithm>
#include <cmath>
namespace sos {
struct PixelSize {
    unsigned x = 0, y = 0;
    bool empty() const { return !x || !y; }
    bool operator==(const PixelSize &) const = default;
};
/// The three coordinate spaces of one frame.
/// - window: input and HUD layout units (points on macOS), as reported by the window system.
/// - drawable: physical pixels of the window's framebuffer (2x window on Retina when enabled).
/// - scene: pixels of the off-screen world image, drawable scaled by the render scale.
/// The aspect ratio always comes from the drawable, so picking in window units stays exact at
/// every render scale even though the scene size is rounded to whole pixels.
struct FrameSize {
    PixelSize window, drawable, scene;
    double contentScale = 1; // drawable pixels per window unit
    double aspect = 1;
    float renderScale = 1;

    static FrameSize make(PixelSize window, PixelSize drawable, float renderScale) {
        FrameSize f;
        if (window.empty())
            return f;
        if (drawable.empty())
            drawable = window;
        renderScale = std::clamp(renderScale, .25f, 1.f);
        f.window = window;
        f.drawable = drawable;
        f.renderScale = renderScale;
        auto scaled = [&](unsigned v) {
            return std::max(1u, unsigned(std::lround(double(v) * renderScale)));
        };
        f.scene = {scaled(drawable.x), scaled(drawable.y)};
        f.contentScale = double(drawable.x) / window.x;
        f.aspect = double(drawable.x) / drawable.y;
        return f;
    }
    bool empty() const { return window.empty(); }
    /// Window coordinates (origin top left) to normalized device coordinates (+Y up).
    double ndcX(double windowX) const { return 2 * windowX / std::max(1u, window.x) - 1; }
    double ndcY(double windowY) const { return 1 - 2 * windowY / std::max(1u, window.y); }
};
} // namespace sos
