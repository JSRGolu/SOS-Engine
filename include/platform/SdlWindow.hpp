#pragma once
#include "render/FrameSize.hpp"
#include <optional>
#include <string>
#include <string_view>

struct SDL_Window;

namespace sos {

struct DialogFilter {
    const char *name = "All Files";
    const char *pattern = "*";
};

/// Cross-platform SDL3 window & native handle / dialog wrapper (SosEngineLib).
class SdlWindow {
    SDL_Window *window_ = nullptr;
    bool ownsInit_ = false;
    bool highDpi_ = true;

  public:
    SdlWindow(std::string_view title, unsigned width, unsigned height, bool fullscreen = false,
              bool highDpi = true);
    ~SdlWindow();
    SdlWindow(const SdlWindow &) = delete;
    SdlWindow &operator=(const SdlWindow &) = delete;

    bool isOpen() const { return window_ != nullptr; }
    SDL_Window *handle() const { return window_; }

    /// Returns native HWND (Win32), CAMetalLayer* (macOS), or X11/Wayland handle for Filament SwapChain.
    void *nativeWindowHandle() const;

    PixelSize windowSize() const;
    PixelSize drawableSize() const;
    float contentScale() const;
    FrameSize frameSize(float renderScale = 1.f) const;

    void setTitle(std::string_view title);
    void setFullscreen(bool fullscreen);
    void setCursorVisible(bool visible);
    void setRelativeMouseMode(bool enabled);

    std::string clipboardText() const;
    void setClipboardText(std::string_view text);

    /// Blocking native file dialogs backed by SDL3.
    std::optional<std::string> openFileDialog(std::string_view defaultPath = {},
                                              const DialogFilter *filters = nullptr,
                                              int filterCount = 0);
    std::optional<std::string> saveFileDialog(std::string_view defaultPath = {},
                                              const DialogFilter *filters = nullptr,
                                              int filterCount = 0);
    std::optional<std::string> openFolderDialog(std::string_view defaultPath = {});
};

} // namespace sos
