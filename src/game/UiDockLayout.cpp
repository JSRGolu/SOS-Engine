#include "game/UiDockLayout.hpp"
#include <algorithm>

namespace sos {

UiDockRects UiDockLayout::update(UiContext &ui, UiDockState &state) {
    const float winW = std::max(320.f, ui.input().windowWidth);
    const float winH = std::max(240.f, ui.input().windowHeight);
    constexpr float kSplitW = 5.f;
    constexpr float kMinCenterW = 240.f;
    constexpr float kMinCenterH = 160.f;
    constexpr float kMinLeftW = 180.f;
    constexpr float kMinRightW = 220.f;
    constexpr float kMinBottomH = 120.f;

    UiDockRects r{};
    r.menuBar = {0.f, 0.f, winW, state.menuBarHeight};
    r.toolbar = {0.f, r.menuBar.h, winW, state.toolbarHeight};
    r.statusBar = {0.f, winH - state.statusBarHeight, winW, state.statusBarHeight};

    const float workTop = r.menuBar.h + r.toolbar.h;
    const float workH = std::max(kMinCenterH, winH - workTop - r.statusBar.h);

    float bottomH = 0.f;
    if (state.showBottom && workH > kMinCenterH + kMinBottomH + kSplitW) {
        float maxBottom = workH - kMinCenterH - kSplitW;
        bottomH = std::clamp(state.bottomHeight > 0.f ? state.bottomHeight : 180.f, kMinBottomH,
                             maxBottom);
    }

    const float midH = std::max(kMinCenterH, workH - (bottomH > 0.f ? (bottomH + kSplitW) : 0.f));

    float leftW = 0.f;
    float rightW = 0.f;
    if (state.showLeft) {
        float maxLeft = std::max(kMinLeftW, winW * 0.42f);
        leftW = std::clamp(state.leftWidth, kMinLeftW, maxLeft);
    }
    if (state.showRight) {
        float maxRight = std::max(kMinRightW, winW * 0.42f);
        rightW = std::clamp(state.rightWidth, kMinRightW, maxRight);
    }
    const float splitTotal = (state.showLeft ? kSplitW : 0.f) + (state.showRight ? kSplitW : 0.f);
    if (leftW + rightW + splitTotal + kMinCenterW > winW) {
        float avail = std::max(0.f, winW - kMinCenterW - splitTotal);
        float sum = leftW + rightW;
        if (sum > 1.f) {
            leftW *= avail / sum;
            rightW *= avail / sum;
        }
    }

    auto &canvas = ui.canvas();
    const auto &th = ui.theme();

    // Handle left splitter drag BEFORE finalizing center rect (zero 1-frame resize lag).
    if (state.showLeft && leftW > 0.f) {
        UiRect splitL{leftW, workTop, kSplitW, midH};
        auto st = ui.interact("##dock_split_left", splitL, false);
        if (st.held && std::abs(st.dragDeltaX) > 0.f) {
            float maxL = std::min(winW * 0.42f, winW - rightW - splitTotal - kMinCenterW);
            leftW = std::clamp(leftW + st.dragDeltaX, kMinLeftW, std::max(kMinLeftW, maxL));
            state.leftWidth = leftW;
            splitL.x = leftW;
        }
        canvas.rect(splitL.x, splitL.y, splitL.w, splitL.h,
                    (st.hovered || st.held) ? th.accent : th.headerBg,
                    (st.hovered || st.held) ? 0.85f : 0.95f);
    }

    // Handle right splitter drag BEFORE finalizing center rect.
    if (state.showRight && rightW > 0.f) {
        UiRect splitR{winW - rightW - kSplitW, workTop, kSplitW, midH};
        auto st = ui.interact("##dock_split_right", splitR, false);
        if (st.held && std::abs(st.dragDeltaX) > 0.f) {
            float maxR = std::min(winW * 0.42f, winW - leftW - splitTotal - kMinCenterW);
            rightW = std::clamp(rightW - st.dragDeltaX, kMinRightW, std::max(kMinRightW, maxR));
            state.rightWidth = rightW;
            splitR.x = winW - rightW - kSplitW;
        }
        canvas.rect(splitR.x, splitR.y, splitR.w, splitR.h,
                    (st.hovered || st.held) ? th.accent : th.headerBg,
                    (st.hovered || st.held) ? 0.85f : 0.95f);
    }

    // Handle optional bottom splitter drag.
    if (bottomH > 0.f) {
        UiRect splitB{0.f, workTop + midH, winW, kSplitW};
        auto st = ui.interact("##dock_split_bottom", splitB, false);
        if (st.held && std::abs(st.dragDeltaY) > 0.f) {
            float maxB = workH - kMinCenterH - kSplitW;
            bottomH = std::clamp(bottomH - st.dragDeltaY, kMinBottomH, std::max(kMinBottomH, maxB));
            state.bottomHeight = bottomH;
            splitB.y = workTop + (workH - bottomH - kSplitW);
        }
        canvas.rect(splitB.x, splitB.y, splitB.w, splitB.h,
                    (st.hovered || st.held) ? th.accent : th.headerBg,
                    (st.hovered || st.held) ? 0.85f : 0.95f);
    }

    const float finalMidH =
        std::max(kMinCenterH, workH - (bottomH > 0.f ? (bottomH + kSplitW) : 0.f));
    const float centerX = state.showLeft ? (leftW + kSplitW) : 0.f;
    const float centerRight = state.showRight ? (winW - rightW - kSplitW) : winW;

    if (state.showLeft)
        r.left = {0.f, workTop, leftW, finalMidH};
    if (state.showRight)
        r.right = {winW - rightW, workTop, rightW, finalMidH};
    r.center = {centerX, workTop, std::max(1.f, centerRight - centerX), finalMidH};
    if (bottomH > 0.f)
        r.bottom = {0.f, workTop + finalMidH + kSplitW, winW, bottomH};

    return r;
}

} // namespace sos
