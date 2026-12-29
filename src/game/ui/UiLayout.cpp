#include "UiInternal.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

UiRect UiContext::anchoredRect(UiAnchor anchor, float w, float h, float offsetX,
                               float offsetY) const {
    const float winW = std::max(1.f, in_.windowWidth);
    const float winH = std::max(1.f, in_.windowHeight);
    if (anchor == UiAnchor::Stretch) {
        const float rw = w > 0.f ? w : std::max(0.f, winW - 2.f * offsetX);
        const float rh = h > 0.f ? h : std::max(0.f, winH - 2.f * offsetY);
        return {offsetX, offsetY, rw, rh};
    }

    float x = offsetX;
    float y = offsetY;
    switch (anchor) {
    case UiAnchor::TopLeft:
        x = offsetX;
        y = offsetY;
        break;
    case UiAnchor::TopCenter:
        x = (winW - w) * 0.5f + offsetX;
        y = offsetY;
        break;
    case UiAnchor::TopRight:
        x = winW - w - offsetX;
        y = offsetY;
        break;
    case UiAnchor::CenterLeft:
        x = offsetX;
        y = (winH - h) * 0.5f + offsetY;
        break;
    case UiAnchor::Center:
        x = (winW - w) * 0.5f + offsetX;
        y = (winH - h) * 0.5f + offsetY;
        break;
    case UiAnchor::CenterRight:
        x = winW - w - offsetX;
        y = (winH - h) * 0.5f + offsetY;
        break;
    case UiAnchor::BottomLeft:
        x = offsetX;
        y = winH - h - offsetY;
        break;
    case UiAnchor::BottomCenter:
        x = (winW - w) * 0.5f + offsetX;
        y = winH - h - offsetY;
        break;
    case UiAnchor::BottomRight:
        x = winW - w - offsetX;
        y = winH - h - offsetY;
        break;
    case UiAnchor::Stretch:
        break;
    }
    return {x, y, w, h};
}

UiRect UiContext::nextRect(float height, float explicitWidth, float intrinsicWidth) {
    if (!rows_.empty()) {
        auto &row = rows_.back();
        float x = row.startX;
        for (int i = 0; i < row.currentCol && i < int(row.colWidths.size()); ++i)
            x += row.colWidths[size_t(i)] + row.gap;
        float colW =
            row.currentCol < int(row.colWidths.size()) ? row.colWidths[size_t(row.currentCol)]
                                                       : 100.f;
        float w = explicitWidth > 0.f ? explicitWidth : colW;
        float h = row.height > 0.f ? row.height : height;
        ++row.currentCol;
        if (!containers_.empty())
            containers_.back().maxItemW = std::max(containers_.back().maxItemW, (x + w) - row.startX);
        return {x, row.y, w, h};
    }
    if (!containers_.empty()) {
        auto &c = containers_.back();
        if (c.kind == LayoutKind::HStack) {
            float w = explicitWidth > 0.f ? explicitWidth
                                          : (intrinsicWidth > 0.f ? intrinsicWidth : 140.f);
            float h = c.rowHeight > 0.f ? c.rowHeight : height;
            UiRect r{c.cursorX, c.cursorY, w, h};
            c.cursorX += w + c.gap;
            c.maxRowItemH = std::max(c.maxRowItemH, h);
            c.maxItemW = std::max(c.maxItemW, c.cursorX - c.startX);
            return r;
        }
        if (c.kind == LayoutKind::Grid) {
            int col = c.gridIndex % c.gridCols;
            int row = c.gridIndex / c.gridCols;
            float w = explicitWidth > 0.f ? std::min(explicitWidth, c.gridCellW) : c.gridCellW;
            float h = c.gridCellH > 0.f ? c.gridCellH : height;
            UiRect r{c.startX + float(col) * (c.gridCellW + c.gap),
                     c.startY + float(row) * (h + c.gap), w, h};
            ++c.gridIndex;
            c.cursorY = std::max(c.cursorY, r.y + h + c.gap);
            c.maxItemW = std::max(c.maxItemW, (r.x + w) - c.startX);
            return r;
        }
        float w = explicitWidth > 0.f
                      ? explicitWidth
                      : (c.shrinkWidth
                             ? std::min(c.contentWidth,
                                        intrinsicWidth > 0.f ? intrinsicWidth : 160.f)
                             : c.contentWidth);
        UiRect r{c.cursorX, c.cursorY, w, height};
        c.cursorY += height + c.gap;
        c.maxItemW = std::max(c.maxItemW, w);
        return r;
    }
    float w = explicitWidth > 0.f ? explicitWidth : (intrinsicWidth > 0.f ? intrinsicWidth : 240.f);
    return {16.f, 16.f, w, height};
}

void UiContext::advanceCursor(float height) {
    if (!containers_.empty() && rows_.empty()) {
        auto &c = containers_.back();
        if (c.kind == LayoutKind::HStack)
            c.maxRowItemH = std::max(c.maxRowItemH, height);
        else
            c.cursorY += height + c.gap;
    }
}

UiRect UiContext::allocateRect(float width, float height) {
    return nextRect(height, width, width);
}

bool UiContext::beginPanel(std::string_view id, float x, float y, float w, float h,
                           std::string title, float bottomReserved, float *scrollOffset,
                           UiPanelMode mode) {
    if (!canvas_)
        return false;
    pushId(id);
    UiRect bounds{x, y, w, h};
    if (mode == UiPanelMode::Interactive)
        registerHitRect(bounds);
    const bool hasTitle = !title.empty();
    float headerH = 31.f;
    if (hasTitle && theme_.font && theme_.font->valid())
        headerH = std::max(31.f, HudCanvas::measureTextHeight(theme_.fontScale, theme_.font) + 12.f);
    if (mode != UiPanelMode::FramelessPassive) {
        canvas_->panel(x, y, w, h, std::move(title), theme_.panelBg, theme_.panelAlpha,
                       theme_.accent, theme_.font, theme_.fontScale);
    }
    const float topOffset = hasTitle ? (headerH + 11.f) : theme_.padding;
    const float viewTop = y + topOffset;
    const float bottomPad = bottomReserved > 0.f ? bottomReserved : theme_.padding * 0.5f;
    const float viewH = std::max(0.f, h - topOffset - bottomPad);
    const float appliedScroll = scrollOffset ? std::max(0.f, *scrollOffset) : 0.f;
    const float scrollbarReserve = scrollOffset ? 8.f : 0.f;
    const UiRect clip{x + 2.f, viewTop - 2.f, std::max(0.f, w - 4.f), std::max(0.f, viewH + 4.f)};
    canvas_->pushClip(clip.x, clip.y, clip.w, clip.h);

    ContainerFrame frame;
    frame.kind = LayoutKind::Panel;
    frame.bounds = bounds;
    frame.clipBounds = clip;
    frame.startX = x + theme_.padding;
    frame.startY = viewTop;
    frame.cursorX = frame.startX;
    frame.cursorY = viewTop - appliedScroll;
    frame.viewHeight = viewH;
    frame.contentWidth = std::max(0.f, w - 2.f * theme_.padding - scrollbarReserve);
    frame.gap = theme_.spacing;
    frame.appliedScroll = appliedScroll;
    frame.scrollOffset = scrollOffset;
    frame.clipped = true;
    frame.drawScrollTrack = (scrollOffset != nullptr);
    containers_.push_back(frame);
    return true;
}

bool UiContext::beginAnchoredPanel(std::string_view id, UiAnchor anchor, float w, float h,
                                   float offsetX, float offsetY, std::string title,
                                   UiPanelMode mode, float bottomReserved, float *scrollOffset) {
    UiRect r = anchoredRect(anchor, w, h, offsetX, offsetY);
    return beginPanel(id, r.x, r.y, r.w, r.h, std::move(title), bottomReserved, scrollOffset, mode);
}

void UiContext::closeContainer(LayoutKind expected) {
    if (containers_.empty()) {
        popId();
        return;
    }
    auto c = containers_.back();
    if (c.kind != expected && expected != LayoutKind::Panel) {
        popId();
        return;
    }
    if (c.clipped && canvas_)
        canvas_->popClip();

    if (c.scrollOffset && canvas_) {
        float totalContentH = std::max(0.f, (c.cursorY + c.appliedScroll) - c.startY);
        float maxScroll = std::max(0.f, totalContentH - c.viewHeight);
        if (maxScroll > 1.f && c.bounds.contains(in_.mouseX, in_.mouseY) &&
            std::abs(in_.scrollY) > 1e-4f && !widgetConsumedScroll_) {
            *c.scrollOffset = std::clamp(*c.scrollOffset - in_.scrollY * 24.f, 0.f, maxScroll);
            widgetConsumedScroll_ = true;
        } else {
            *c.scrollOffset = std::clamp(*c.scrollOffset, 0.f, maxScroll);
        }
        if (c.drawScrollTrack && maxScroll > 1.f && c.viewHeight > 24.f) {
            float trackX = c.bounds.x + c.bounds.w - 8.f;
            float trackY = c.startY;
            float trackH = c.viewHeight;
            float thumbH = std::max(24.f, trackH * (c.viewHeight / totalContentH));
            float t = *c.scrollOffset / maxScroll;
            float thumbY = trackY + t * (trackH - thumbH);
            canvas_->roundedRect(trackX, trackY, 4.f, trackH, theme_.controlBg, 0.7f, 2.f);
            canvas_->roundedRect(trackX, thumbY, 4.f, thumbH, theme_.accent, 0.85f, 2.f);
        }
    }

    if (c.isModal && activeModalDepth_ > 0)
        --activeModalDepth_;
    if (c.isPopup && activePopupDepth_ > 0)
        --activePopupDepth_;
    if (c.pushedLayer && canvas_)
        canvas_->popLayer();

    containers_.pop_back();

    // Propagate consumed bounds to enclosing container for nested stacks/grids.
    if (!containers_.empty()) {
        float usedW = 0.f;
        float usedH = 0.f;
        if (c.kind == LayoutKind::VStack) {
            usedH = std::max(0.f, c.cursorY - c.startY);
            if (usedH > c.gap)
                usedH -= c.gap;
            usedH += 2.f * c.pad;
            usedW = c.maxItemW + 2.f * c.pad;
        } else if (c.kind == LayoutKind::HStack) {
            usedH = (c.maxRowItemH > 0.f ? c.maxRowItemH : c.rowHeight) + 2.f * c.pad;
            usedW = std::max(0.f, c.cursorX - c.startX);
            if (usedW > c.gap)
                usedW -= c.gap;
            usedW += 2.f * c.pad;
        } else if (c.kind == LayoutKind::Grid) {
            int rowsUsed = (c.gridIndex + c.gridCols - 1) / c.gridCols;
            int colsUsed = std::min(c.gridIndex, c.gridCols);
            usedH = rowsUsed > 0 ? (float(rowsUsed) * c.gridCellH +
                                    float(std::max(0, rowsUsed - 1)) * c.gap)
                                 : 0.f;
            usedW = colsUsed > 0 ? (float(colsUsed) * c.gridCellW +
                                    float(std::max(0, colsUsed - 1)) * c.gap)
                                 : 0.f;
            usedW = std::max(usedW, c.maxItemW);
        }

        if (c.kind == LayoutKind::VStack || c.kind == LayoutKind::HStack ||
            c.kind == LayoutKind::Grid) {
            auto &parent = containers_.back();
            if (parent.kind == LayoutKind::HStack && rows_.empty()) {
                parent.cursorX += usedW + parent.gap;
                parent.maxRowItemH = std::max(parent.maxRowItemH, usedH);
                parent.maxItemW = std::max(parent.maxItemW, parent.cursorX - parent.startX);
            } else {
                parent.maxItemW = std::max(parent.maxItemW, usedW);
                advanceCursor(usedH);
            }
        }
    }
    popId();
}

void UiContext::endPanel() { closeContainer(LayoutKind::Panel); }

bool UiContext::beginVStack(std::string_view id, float gap, float padding) {
    if (!canvas_)
        return false;
    pushId(id);
    const bool parentIsHStack = (!containers_.empty() && rows_.empty() &&
                                 containers_.back().kind == LayoutKind::HStack);
    float sx = containers_.empty() ? 16.f : containers_.back().cursorX;
    float sy = containers_.empty() ? 16.f : containers_.back().cursorY;
    float w = containers_.empty() ? 240.f : containers_.back().contentWidth;
    if (!rows_.empty()) {
        UiRect cell = nextRect(0.f);
        sx = cell.x;
        sy = cell.y;
        w = cell.w;
    } else if (parentIsHStack) {
        const auto &p = containers_.back();
        w = std::max(40.f, (p.startX + p.contentWidth) - p.cursorX);
    }
    ContainerFrame f;
    f.kind = LayoutKind::VStack;
    f.bounds = {sx, sy, w, 0.f};
    f.startX = sx + padding;
    f.startY = sy + padding;
    f.cursorX = f.startX;
    f.cursorY = f.startY;
    f.contentWidth = std::max(0.f, w - 2.f * padding);
    f.gap = gap >= 0.f ? gap : theme_.spacing;
    f.pad = padding;
    f.shrinkWidth = parentIsHStack;
    containers_.push_back(f);
    return true;
}

void UiContext::endVStack() { closeContainer(LayoutKind::VStack); }

bool UiContext::beginHStack(std::string_view id, float height, float gap, float padding) {
    if (!canvas_)
        return false;
    pushId(id);
    float sx = containers_.empty() ? 16.f : containers_.back().cursorX;
    float sy = containers_.empty() ? 16.f : containers_.back().cursorY;
    float w = containers_.empty() ? 240.f : containers_.back().contentWidth;
    if (!rows_.empty()) {
        UiRect cell = nextRect(height > 0.f ? height : effectiveRowHeight());
        sx = cell.x;
        sy = cell.y;
        w = cell.w;
    }
    ContainerFrame f;
    f.kind = LayoutKind::HStack;
    f.bounds = {sx, sy, w, height};
    f.startX = sx + padding;
    f.startY = sy + padding;
    f.cursorX = f.startX;
    f.cursorY = f.startY;
    f.contentWidth = std::max(0.f, w - 2.f * padding);
    f.gap = gap >= 0.f ? gap : theme_.spacing;
    f.pad = padding;
    f.rowHeight = height > 0.f ? height : effectiveRowHeight();
    containers_.push_back(f);
    return true;
}

void UiContext::endHStack() { closeContainer(LayoutKind::HStack); }

bool UiContext::beginGrid(std::string_view id, int columns, float cellHeight, float gap) {
    if (!canvas_)
        return false;
    pushId(id);
    columns = std::max(1, columns);
    const bool parentIsHStack = (!containers_.empty() && rows_.empty() &&
                                 containers_.back().kind == LayoutKind::HStack);
    float sx = containers_.empty() ? 16.f : containers_.back().cursorX;
    float sy = containers_.empty() ? 16.f : containers_.back().cursorY;
    float w = containers_.empty() ? 240.f : containers_.back().contentWidth;
    float g = gap >= 0.f ? gap : theme_.spacing;
    if (!rows_.empty()) {
        UiRect cell = nextRect(0.f);
        sx = cell.x;
        sy = cell.y;
        w = cell.w;
    } else if (parentIsHStack) {
        const auto &p = containers_.back();
        float avail = std::max(40.f, (p.startX + p.contentWidth) - p.cursorX);
        float defaultCellW =
            std::min(110.f, std::max(32.f, (avail - g * float(columns - 1)) / float(columns)));
        w = float(columns) * defaultCellW + g * float(columns - 1);
    }
    float cellW = std::max(8.f, (w - g * float(columns - 1)) / float(columns));
    ContainerFrame f;
    f.kind = LayoutKind::Grid;
    f.bounds = {sx, sy, w, 0.f};
    f.startX = sx;
    f.startY = sy;
    f.cursorX = sx;
    f.cursorY = sy;
    f.contentWidth = w;
    f.gap = g;
    f.gridCols = columns;
    f.gridCellW = cellW;
    f.gridCellH = cellHeight > 0.f ? cellHeight : effectiveRowHeight();
    containers_.push_back(f);
    return true;
}

void UiContext::endGrid() { closeContainer(LayoutKind::Grid); }

bool UiContext::beginScrollArea(std::string_view id, float width, float height,
                                float &scrollOffset) {
    if (!canvas_)
        return false;
    UiRect r = nextRect(height, width);
    pushId(id);
    registerHitRect(r);
    float applied = std::max(0.f, scrollOffset);
    canvas_->roundedRect(r.x, r.y, r.w, r.h, theme_.panelBg, theme_.panelAlpha * 0.55f,
                         theme_.cornerRadius, 1.f, theme_.border, theme_.borderAlpha * 0.7f);
    UiRect clip{r.x + 2.f, r.y + 2.f, std::max(0.f, r.w - 4.f), std::max(0.f, r.h - 4.f)};
    canvas_->pushClip(clip.x, clip.y, clip.w, clip.h);

    ContainerFrame f;
    f.kind = LayoutKind::ScrollArea;
    f.bounds = r;
    f.clipBounds = clip;
    f.startX = r.x + 6.f;
    f.startY = r.y + 6.f;
    f.cursorX = f.startX;
    f.cursorY = f.startY - applied;
    f.viewHeight = std::max(0.f, r.h - 12.f);
    f.contentWidth = std::max(0.f, r.w - 20.f);
    f.gap = theme_.spacing;
    f.appliedScroll = applied;
    f.scrollOffset = &scrollOffset;
    f.clipped = true;
    f.drawScrollTrack = true;
    containers_.push_back(f);
    return true;
}

void UiContext::endScrollArea() { closeContainer(LayoutKind::ScrollArea); }

bool UiContext::beginModal(std::string_view id, float w, float h, std::string title, bool *open,
                           bool dimBackdrop) {
    if (!canvas_)
        return false;
    if (open && !*open)
        return false;

    modalActiveThisFrame_ = true;
    wantsEscape_ = true;
    wantKeyboard_ = true;
    wantMouse_ = true;

    if (open && in_.keyEscape && !hostBlocked_) {
        *open = false;
        return false;
    }

    canvas_->pushLayer(ui_detail::kModalLayer);
    ++activeModalDepth_;

    UiRect full{0.f, 0.f, in_.windowWidth, in_.windowHeight};
    registerHitRect(full);
    if (dimBackdrop)
        canvas_->rect(0.f, 0.f, in_.windowWidth, in_.windowHeight, {.02, .03, .04}, 0.62f);

    UiRect r = anchoredRect(UiAnchor::Center, w, h);
    canvas_->shadowRect(r.x, r.y, r.w, r.h, 8.f, 18.f, 0.48f);

    if (!beginPanel(id, r.x, r.y, r.w, r.h, std::move(title), 0.f, nullptr,
                    UiPanelMode::Interactive)) {
        --activeModalDepth_;
        canvas_->popLayer();
        return false;
    }
    containers_.back().pushedLayer = true;
    containers_.back().isModal = true;
    return true;
}

void UiContext::endModal() { closeContainer(LayoutKind::Panel); }

bool UiContext::beginPopup(std::string_view id, UiRect bounds, bool *open) {
    if (!canvas_)
        return false;
    if (open && !*open)
        return false;

    bounds.x = std::clamp(bounds.x, 6.f, std::max(6.f, in_.windowWidth - bounds.w - 6.f));
    bounds.y = std::clamp(bounds.y, 6.f, std::max(6.f, in_.windowHeight - bounds.h - 6.f));

    if (open && !hostBlocked_ &&
        (in_.keyEscape || (in_.mousePressed && !bounds.contains(in_.mouseX, in_.mouseY)))) {
        *open = false;
        return false;
    }

    popupActiveThisFrame_ = true;
    wantsEscape_ = true;
    currentOverlayBlockRects_.push_back(bounds);

    canvas_->pushLayer(ui_detail::kPopupLayer);
    ++activePopupDepth_;
    canvas_->shadowRect(bounds.x, bounds.y, bounds.w, bounds.h, 6.f, 12.f, 0.42f);

    if (!beginPanel(id, bounds.x, bounds.y, bounds.w, bounds.h, {}, 0.f, nullptr,
                    UiPanelMode::Interactive)) {
        --activePopupDepth_;
        canvas_->popLayer();
        return false;
    }
    containers_.back().pushedLayer = true;
    containers_.back().isPopup = true;
    containers_.back().popupOpenPtr = open;
    return true;
}

void UiContext::endPopup() { closeContainer(LayoutKind::Panel); }

void UiContext::beginRow(int columns, float height) {
    columns = std::max(1, columns);
    float h = height > 0.f ? height : effectiveRowHeight();
    float startX = containers_.empty() ? 16.f : containers_.back().cursorX;
    float y = containers_.empty() ? 16.f : containers_.back().cursorY;
    float totalW = containers_.empty() ? 240.f : containers_.back().contentWidth;
    float gap = theme_.spacing;
    float colW = std::max(10.f, (totalW - gap * float(columns - 1)) / float(columns));
    rows_.push_back({startX, y, h, gap, std::vector<float>(size_t(columns), colW), 0});
}

void UiContext::beginSplitRow(float leftFraction, float height, float gap) {
    float frac = std::clamp(leftFraction, 0.15f, 0.85f);
    float h = height > 0.f ? height : effectiveRowHeight();
    float startX = containers_.empty() ? 16.f : containers_.back().cursorX;
    float y = containers_.empty() ? 16.f : containers_.back().cursorY;
    float totalW = containers_.empty() ? 240.f : containers_.back().contentWidth;
    float avail = std::max(20.f, totalW - gap);
    float leftW = std::floor(avail * frac);
    float rightW = std::max(10.f, avail - leftW);
    rows_.push_back({startX, y, h, gap, {leftW, rightW}, 0});
}

void UiContext::endRow() {
    if (!rows_.empty()) {
        float h = rows_.back().height;
        rows_.pop_back();
        advanceCursor(h);
    }
}

void UiContext::spacing(float px) {
    if (!containers_.empty() && rows_.empty()) {
        if (containers_.back().kind == LayoutKind::HStack)
            containers_.back().cursorX += px;
        else
            containers_.back().cursorY += px;
    }
}

void UiContext::separator() {
    if (!canvas_)
        return;
    UiRect r = nextRect(2.f);
    canvas_->rect(r.x, r.y, r.w, 1.f, theme_.border, 0.16f);
}

} // namespace sos
