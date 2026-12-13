#pragma once
#include "game/UiContext.hpp"

namespace sos {

struct UiDockRects {
    UiRect menuBar;
    UiRect toolbar;
    UiRect left;
    UiRect center;
    UiRect right;
    UiRect bottom;
    UiRect statusBar;
};

struct UiDockState {
    float menuBarHeight = 28.f;
    float toolbarHeight = 38.f;
    float statusBarHeight = 24.f;
    float leftWidth = 270.f;
    float rightWidth = 330.f;
    float bottomHeight = 0.f; // Collapsed in M1; ready for M2 Assets/Console dock
    bool showLeft = true;
    bool showRight = true;
    bool showBottom = false;
};

/// Native SOS UI v2 resizable Studio dock layout with interactive splitter bars.
class UiDockLayout {
  public:
    static UiDockRects update(UiContext &ui, UiDockState &state);
};

} // namespace sos
