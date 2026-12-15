#pragma once
#include <array>
#include <cmath>
#include <string>
namespace sos {
enum class WindowMode { Windowed, Fullscreen };
/// Requested edge smoothing.
enum class Antialiasing { Off, Msaa2, Msaa4, Fxaa };
inline const char *name(Antialiasing a) {
    constexpr const char *names[] = {"OFF", "MSAA 2X", "MSAA 4X", "FXAA"};
    return names[int(a)];
}
inline int msaaSamples(Antialiasing a) {
    return a == Antialiasing::Msaa4 ? 4 : a == Antialiasing::Msaa2 ? 2 : 1;
}
/// Presentation choices a game passes to GameHost. Simulation always runs at a fixed 60 Hz,
/// independent of these settings.
struct GraphicsSettings {
    /// Render scale meaning "choose for this display": 100% at 1x, 75% on high-DPI surfaces.
    static constexpr float AutomaticScale = 0;
    static constexpr std::array<float, 4> scales{1.f, .85f, .75f, .5f};

    unsigned width = 1180, height = 740; // window units
    WindowMode mode = WindowMode::Windowed;
    bool highDpi = true;                  // request a full-resolution drawable on Retina
    float renderScale = AutomaticScale;   // world resolution relative to the drawable
    Antialiasing antialiasing = Antialiasing::Off;
    bool vsync = true;
    unsigned frameCap = 0;                // frames per second when VSync is off; 0 = uncapped
    bool dynamicResolution = false;       // opt-in GPU-timed scale adjustment (Milestone E)
    float targetGpuMs = 10.f;             // GPU pass budget when dynamicResolution is enabled
    bool depthPrePass = false;            // opt-in Z pre-pass for dense scenes with heavy overdraw
    bool settingsMenu = true;             // Milestone 4: F1 / Esc live in-game settings overlay
    bool pauseOnSettingsMenu = false;     // keep 3D scene running live behind settings by default
    bool showHostBar = true;              // UI v2: set false to hide GameHost's bottom selector strip
    bool enableHostHotkeys = true;        // M5: set false in standalone games to disable 1-9 / R dev hotkeys
    std::string windowTitle = "SOS";      // M5: standalone window title
    std::string settingsPath;             // optional .cfg file path for auto load/save
#ifdef NDEBUG
    bool debugOverlay = false;            // F3 frame stats and render-scale cycling
#else
    bool debugOverlay = true;
#endif

    /// Snaps to the nearest supported scale, resolving AutomaticScale for the given display.
    float resolvedScale(double contentScale) const {
        float wanted = renderScale > 0 ? renderScale : (contentScale > 1.25 ? .75f : 1.f);
        float best = scales[0];
        for (float s : scales)
            if (std::abs(s - wanted) < std::abs(best - wanted))
                best = s;
        return best;
    }
};
} // namespace sos
