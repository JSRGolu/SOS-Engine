#include "platform/SdlWindow.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace sos {
namespace {

struct BlockingDialogState {
    bool done = false;
    std::optional<std::string> path;
};

void SDLCALL onDialogComplete(void *userdata, const char *const *filelist, int /*filter*/) {
    auto *st = static_cast<BlockingDialogState *>(userdata);
    if (filelist && filelist[0] && filelist[0][0] != '\0')
        st->path = std::string(filelist[0]);
    st->done = true;
}

std::optional<std::string> waitDialog(SDL_Window *win, int kind, std::string_view defaultPath,
                                      const DialogFilter *filters, int filterCount) {
    BlockingDialogState st;
    std::vector<SDL_DialogFileFilter> sdlFilters;
    if (filters && filterCount > 0) {
        sdlFilters.reserve(std::size_t(filterCount));
        for (int i = 0; i < filterCount; ++i)
            sdlFilters.push_back({filters[i].name, filters[i].pattern});
    }
    std::string defStr(defaultPath);
    const char *defPtr = defStr.empty() ? nullptr : defStr.c_str();
    const SDL_DialogFileFilter *fPtr = sdlFilters.empty() ? nullptr : sdlFilters.data();

    if (kind == 0)
        SDL_ShowOpenFileDialog(onDialogComplete, &st, win, fPtr, int(sdlFilters.size()), defPtr,
                               false);
    else if (kind == 1)
        SDL_ShowSaveFileDialog(onDialogComplete, &st, win, fPtr, int(sdlFilters.size()), defPtr);
    else
        SDL_ShowOpenFolderDialog(onDialogComplete, &st, win, defPtr, false);

    while (!st.done) {
        SDL_PumpEvents();
        SDL_Delay(10);
    }
    return st.path;
}

} // namespace

SdlWindow::SdlWindow(std::string_view title, unsigned width, unsigned height, bool fullscreen,
                     bool highDpi)
    : highDpi_(highDpi) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD))
            throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());
        ownsInit_ = true;
    }

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    if (highDpi_)
        flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (fullscreen)
        flags |= SDL_WINDOW_FULLSCREEN;

    std::string titleStr(title);
    window_ = SDL_CreateWindow(titleStr.c_str(), int(std::max(1u, width)),
                               int(std::max(1u, height)), flags);
    if (!window_) {
        if (ownsInit_)
            SDL_Quit();
        throw std::runtime_error(std::string("SDL_CreateWindow failed: ") + SDL_GetError());
    }
}

SdlWindow::~SdlWindow() {
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (ownsInit_) {
        SDL_Quit();
        ownsInit_ = false;
    }
}

void *SdlWindow::nativeWindowHandle() const {
    if (!window_)
        return nullptr;
    SDL_PropertiesID props = SDL_GetWindowProperties(window_);
#if defined(_WIN32)
    return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__linux__)
    if (void *wl = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr))
        return wl;
    return reinterpret_cast<void *>(
        SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
#else
    (void)props;
    return nullptr;
#endif
}

PixelSize SdlWindow::windowSize() const {
    if (!window_)
        return {1, 1};
    int w = 1, h = 1;
    SDL_GetWindowSize(window_, &w, &h);
    return {unsigned(std::max(1, w)), unsigned(std::max(1, h))};
}

PixelSize SdlWindow::drawableSize() const {
    if (!window_)
        return {1, 1};
    int w = 1, h = 1;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return {unsigned(std::max(1, w)), unsigned(std::max(1, h))};
}

float SdlWindow::contentScale() const {
    if (!window_)
        return 1.f;
    float s = SDL_GetWindowDisplayScale(window_);
    return (std::isfinite(s) && s > 0.f) ? s : 1.f;
}

FrameSize SdlWindow::frameSize(float renderScale) const {
    return FrameSize::make(windowSize(), drawableSize(), renderScale);
}

void SdlWindow::setTitle(std::string_view title) {
    if (window_) {
        std::string s(title);
        SDL_SetWindowTitle(window_, s.c_str());
    }
}

void SdlWindow::setFullscreen(bool fullscreen) {
    if (window_)
        SDL_SetWindowFullscreen(window_, fullscreen);
}

void SdlWindow::setCursorVisible(bool visible) {
    if (visible)
        SDL_ShowCursor();
    else
        SDL_HideCursor();
}

void SdlWindow::setRelativeMouseMode(bool enabled) {
    if (window_)
        SDL_SetWindowRelativeMouseMode(window_, enabled);
}

std::string SdlWindow::clipboardText() const {
    char *txt = SDL_GetClipboardText();
    if (!txt)
        return {};
    std::string out(txt);
    SDL_free(txt);
    return out;
}

void SdlWindow::setClipboardText(std::string_view text) {
    std::string s(text);
    SDL_SetClipboardText(s.c_str());
}

std::optional<std::string> SdlWindow::openFileDialog(std::string_view defaultPath,
                                                     const DialogFilter *filters, int filterCount) {
    return waitDialog(window_, 0, defaultPath, filters, filterCount);
}

std::optional<std::string> SdlWindow::saveFileDialog(std::string_view defaultPath,
                                                     const DialogFilter *filters, int filterCount) {
    return waitDialog(window_, 1, defaultPath, filters, filterCount);
}

std::optional<std::string> SdlWindow::openFolderDialog(std::string_view defaultPath) {
    return waitDialog(window_, 2, defaultPath, nullptr, 0);
}

} // namespace sos
