#include "game/UiContext.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace sos {
namespace {
constexpr std::uint64_t kFnvOffset = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;
constexpr int kModalLayer = 100;
constexpr int kPopupLayer = 110;
constexpr int kToastLayer = 150;
constexpr int kTooltipLayer = 200;

std::uint64_t fnvMix(std::uint64_t h, std::string_view s) {
    for (char c : s) {
        h ^= static_cast<unsigned char>(c);
        h *= kFnvPrime;
    }
    return h;
}

struct ParsedSliderFmt {
    bool valid = false;
    bool hasSpec = false;
    std::string prefix;
    std::string suffix;
    bool flagPlus = false;
    bool flagMinus = false;
    bool flagSpace = false;
    bool flagHash = false;
    bool flagZero = false;
    int width = 0;
    bool hasPrecision = false;
    int precision = 6;
    char conv = 'f';
};

ParsedSliderFmt parseSliderFormat(std::string_view fmt) {
    ParsedSliderFmt out;
    if (fmt.empty())
        return out;

    std::size_t i = 0;
    const std::size_t n = fmt.size();
    while (i < n) {
        if (fmt[i] != '%') {
            (out.hasSpec ? out.suffix : out.prefix).push_back(fmt[i]);
            ++i;
            continue;
        }
        if (i + 1 >= n)
            return ParsedSliderFmt{};
        if (fmt[i + 1] == '%') {
            (out.hasSpec ? out.suffix : out.prefix).push_back('%');
            i += 2;
            continue;
        }
        if (out.hasSpec)
            return ParsedSliderFmt{};

        out.hasSpec = true;
        ++i;

        while (i < n) {
            char c = fmt[i];
            if (c == '+') out.flagPlus = true;
            else if (c == '-') out.flagMinus = true;
            else if (c == ' ') out.flagSpace = true;
            else if (c == '#') out.flagHash = true;
            else if (c == '0') out.flagZero = true;
            else break;
            ++i;
        }

        int widthDigits = 0;
        while (i < n && fmt[i] >= '0' && fmt[i] <= '9') {
            if (++widthDigits > 2)
                return ParsedSliderFmt{};
            out.width = out.width * 10 + (fmt[i] - '0');
            ++i;
        }

        if (i < n && fmt[i] == '.') {
            ++i;
            out.hasPrecision = true;
            out.precision = 0;
            int precDigits = 0;
            while (i < n && fmt[i] >= '0' && fmt[i] <= '9') {
                if (++precDigits > 2)
                    return ParsedSliderFmt{};
                out.precision = out.precision * 10 + (fmt[i] - '0');
                ++i;
            }
        }

        if (i >= n)
            return ParsedSliderFmt{};
        char conv = fmt[i];
        if (conv != 'f' && conv != 'F' && conv != 'e' && conv != 'E' &&
            conv != 'g' && conv != 'G' && conv != 'd')
            return ParsedSliderFmt{};
        out.conv = conv;
        if (!out.hasPrecision)
            out.precision = (conv == 'd') ? 1 : 6;
        ++i;
    }

    out.valid = true;
    return out;
}

std::string formatSliderValue(float value, const char *fmt, const char *fallbackFmt = "%.2f") {
    const std::string_view raw =
        (fmt && fmt[0] != '\0') ? std::string_view(fmt) : std::string_view(fallbackFmt);
    ParsedSliderFmt spec = parseSliderFormat(raw);
    if (!spec.valid) {
        char fb[64]{};
        if (fallbackFmt && std::string_view(fallbackFmt) == "%.3f" && (!fmt || fmt[0] == '\0'))
            std::snprintf(fb, sizeof(fb), "%.3f", double(value));
        else
            std::snprintf(fb, sizeof(fb), "%.2f", double(value));
        return fb;
    }
    if (!spec.hasSpec)
        return spec.prefix;

    char numBuf[128]{};
    const double dv = double(value);
    const bool finiteVal = std::isfinite(dv);
    if (spec.conv == 'd') {
        const double clamped = std::clamp(finiteVal ? std::round(dv) : 0.0, -9e15, 9e15);
        const long long iv = static_cast<long long>(clamped);
        if (spec.hasPrecision)
            std::snprintf(numBuf, sizeof(numBuf), "%.*lld", spec.precision, iv);
        else
            std::snprintf(numBuf, sizeof(numBuf), "%lld", iv);
    } else {
        switch (spec.conv) {
        case 'f':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*f" : "%.*f",
                          spec.precision, dv);
            break;
        case 'F':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*F" : "%.*F",
                          spec.precision, dv);
            break;
        case 'e':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*e" : "%.*e",
                          spec.precision, dv);
            break;
        case 'E':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*E" : "%.*E",
                          spec.precision, dv);
            break;
        case 'g':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*g" : "%.*g",
                          spec.precision, dv);
            break;
        case 'G':
            std::snprintf(numBuf, sizeof(numBuf), spec.flagHash ? "%#.*G" : "%.*G",
                          spec.precision, dv);
            break;
        default:
            std::snprintf(numBuf, sizeof(numBuf), "%.2f", dv);
            break;
        }
    }

    std::string numStr(numBuf);
    if (finiteVal && !numStr.empty() && numStr[0] != '-') {
        if (spec.flagPlus)
            numStr.insert(numStr.begin(), '+');
        else if (spec.flagSpace)
            numStr.insert(numStr.begin(), ' ');
    }
    if (spec.width > 0 && numStr.size() < std::size_t(spec.width)) {
        const std::size_t pad = std::size_t(spec.width) - numStr.size();
        if (spec.flagMinus) {
            numStr.append(pad, ' ');
        } else if (spec.flagZero && finiteVal) {
            std::size_t insertPos =
                (!numStr.empty() && (numStr[0] == '-' || numStr[0] == '+' || numStr[0] == ' '))
                    ? 1u
                    : 0u;
            numStr.insert(insertPos, pad, '0');
        } else {
            numStr.insert(0, pad, ' ');
        }
    }

    std::string result;
    result.reserve(spec.prefix.size() + numStr.size() + spec.suffix.size());
    result += spec.prefix;
    result += numStr;
    result += spec.suffix;
    return result;
}
} // namespace

UiTheme UiTheme::darkGlass() { return UiTheme{}; }

UiTheme UiTheme::light() {
    UiTheme t;
    t.panelBg = {.93, .95, .97};
    t.panelAlpha = .94f;
    t.headerBg = {.86, .89, .92};
    t.border = {.20, .26, .32};
    t.borderAlpha = .22f;
    t.controlBg = {.84, .88, .92};
    t.controlHover = {.78, .83, .89};
    t.controlActive = {.70, .77, .85};
    t.accent = {.14, .48, .86};
    t.accentDark = {.10, .34, .64};
    t.text = {.10, .13, .16};
    t.muted = {.38, .44, .50};
    return t;
}

UiTheme UiTheme::minimal() {
    UiTheme t;
    t.panelBg = {.05, .06, .07};
    t.panelAlpha = .72f;
    t.headerBg = {.08, .09, .11};
    t.border = {.80, .82, .85};
    t.borderAlpha = .14f;
    t.controlBg = {.10, .12, .14};
    t.controlHover = {.16, .19, .22};
    t.controlActive = {.22, .26, .30};
    t.accent = {.88, .90, .94};
    t.accentDark = {.38, .42, .48};
    t.cornerRadius = 3.f;
    return t;
}

UiTheme UiTheme::highContrast() {
    UiTheme t;
    t.panelBg = {.02, .02, .03};
    t.panelAlpha = .98f;
    t.headerBg = {.06, .06, .08};
    t.border = {1.0, 1.0, 1.0};
    t.borderAlpha = .75f;
    t.controlBg = {.08, .08, .10};
    t.controlHover = {.18, .18, .22};
    t.controlActive = {.28, .28, .34};
    t.accent = {1.0, .86, .12};
    t.accentDark = {.70, .58, .04};
    t.text = {1.0, 1.0, 1.0};
    t.muted = {.82, .84, .86};
    return t;
}

UiContext::UiId UiContext::makeId(std::string_view label) const {
    UiId h = idStack_.empty() ? kFnvOffset : idStack_.back();
    h ^= 0x9e3779b97f4a7c15ull;
    return fnvMix(h, label);
}

float UiContext::activeTextScale(float bitmapScale) const {
    if (theme_.font && theme_.font->valid())
        return std::max(0.4f, theme_.fontScale);
    return bitmapScale > 0.f ? bitmapScale : theme_.textScale;
}

float UiContext::fitScale(std::string_view text, float preferredScale, float maxWidth,
                          float minBitmapScale) const {
    const float tw = HudCanvas::measureTextWidth(text, preferredScale, theme_.font);
    if (tw <= maxWidth || tw <= 0.f || maxWidth <= 0.f)
        return preferredScale;
    const float minS = (theme_.font && theme_.font->valid()) ? 0.45f : minBitmapScale;
    return std::max(minS, preferredScale * (maxWidth / tw));
}

float UiContext::effectiveRowHeight(float minHeight) const {
    float base = minHeight > 0.f ? minHeight : theme_.rowHeight;
    if (theme_.font && theme_.font->valid()) {
        float textH = HudCanvas::measureTextHeight(theme_.fontScale, theme_.font);
        return std::max(base, textH + 12.f);
    }
    return base;
}

bool UiContext::inHStack() const {
    return rows_.empty() && !containers_.empty() && containers_.back().kind == LayoutKind::HStack;
}

void UiContext::emitSound(UiSoundEvent ev) {
    if (onSound)
        onSound(ev);
}

bool UiContext::pointerAllowed(const UiRect &r) const {
    if (hostBlocked_)
        return false;
    if (modalActivePrevFrame_ && activeModalDepth_ == 0 && activePopupDepth_ == 0)
        return false;
    if (!r.contains(in_.mouseX, in_.mouseY))
        return false;
    for (auto it = containers_.rbegin(); it != containers_.rend(); ++it) {
        if (it->clipped && !it->clipBounds.contains(in_.mouseX, in_.mouseY))
            return false;
        if (it->pushedLayer)
            break;
    }
    return true;
}

void UiContext::beginFrame(HudCanvas &canvas, const UiInput &input) {
    canvas_ = &canvas;
    in_ = input;
    prevHotId_ = hotId_;
    hotId_ = 0;
    lastWidgetId_ = 0;
    lastWidgetHovered_ = false;
    widgetConsumedScroll_ = false;
    lastTextCommitted_ = false;
    caretBlink_ += std::clamp(in_.dt, 0.f, 0.25f);
    if (caretBlink_ > 1.0f)
        caretBlink_ -= 1.0f;

    int prevCount = widgetCounter_;
    widgetCounter_ = 0;
    if (focusedTextId_ == 0) {
        if (prevCount > 0) {
            if (in_.navDown)
                focusedIndex_ = (focusedIndex_ + 1) % prevCount;
            else if (in_.navUp)
                focusedIndex_ = focusedIndex_ <= 0 ? prevCount - 1 : focusedIndex_ - 1;
        } else {
            focusedIndex_ = -1;
        }
    }
    if (in_.mousePressed)
        focusedIndex_ = -1;

    modalActivePrevFrame_ = modalActiveThisFrame_;
    modalActiveThisFrame_ = false;
    popupActiveThisFrame_ = false;
    activeModalDepth_ = 0;
    activePopupDepth_ = 0;

    wantMouse_ = (activeId_ != 0) || (rightActiveId_ != 0) || (openDropdownId_ != 0) ||
                 (openMenuId_ != 0) || (openColorPickerId_ != 0) || dragActive_;
    wantKeyboard_ = false;
    wantsEscape_ = (openDropdownId_ != 0) || (openMenuId_ != 0) || (openColorPickerId_ != 0) ||
                   (dragFloatEditId_ != 0) || dragActive_;
    lastEditStarted_ = false;
    lastEditFinished_ = false;
    inMenuBar_ = false;
    menuOpenedThisFrame_ = false;
    dragConsumedThisFrame_ = false;
    if (dragActive_ && in_.keyEscape) {
        dragActive_ = false;
        dragCandidateId_ = 0;
    }
    if (dragCandidateId_ != 0 && !dragActive_ && in_.mouseDown) {
        float dx = in_.mouseX - dragOriginX_;
        float dy = in_.mouseY - dragOriginY_;
        if (dx * dx + dy * dy >= 25.f) {
            dragActive_ = true;
            activeDragPayload_ = dragCandidatePayload_;
            wantMouse_ = true;
        }
    }

    containers_.clear();
    rows_.clear();
    idStack_.clear();
    themeStack_.clear();
    currentHitRects_.clear();
    pendingTooltip_.clear();

    if (!hasPrevMouse_) {
        prevMouseX_ = in_.mouseX;
        prevMouseY_ = in_.mouseY;
        hasPrevMouse_ = true;
    }
}

void UiContext::endFrame() {
    if (!pendingTooltip_.empty() && canvas_) {
        const float scale = activeTextScale(1.25f);
        const float tw = HudCanvas::measureTextWidth(pendingTooltip_, scale, theme_.font);
        const float th = HudCanvas::measureTextHeight(scale, theme_.font);
        const float w = tw + 18.f;
        const float h = std::max(24.f, th + 12.f);
        const float x =
            std::clamp(tooltipX_ + 12.f, 8.f, std::max(8.f, in_.windowWidth - w - 8.f));
        const float y =
            std::clamp(tooltipY_ + 18.f, 8.f, std::max(8.f, in_.windowHeight - h - 8.f));
        canvas_->pushLayer(kTooltipLayer);
        canvas_->shadowRect(x, y, w, h, 5.f, 8.f, 0.32f);
        canvas_->roundedRect(x, y, w, h, {.05, .06, .075}, 0.96f, 5.f, 1.f, theme_.accent, 0.65f);
        canvas_->textAligned(x + 9.f, y, tw, h, pendingTooltip_, scale, theme_.text,
                             TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
        canvas_->popLayer();
    }

    if (dragActive_ && canvas_) {
        const float sc = activeTextScale(1.2f);
        std::string txt = activeDragPayload_.label.empty() ? activeDragPayload_.type
                                                           : activeDragPayload_.label;
        const float tw = HudCanvas::measureTextWidth(txt, sc, theme_.font);
        const float pw = std::clamp(tw + 24.f, 70.f, 260.f);
        const float ph = 26.f;
        const float px = std::clamp(in_.mouseX + 14.f, 6.f, std::max(6.f, in_.windowWidth - pw - 6.f));
        const float py = std::clamp(in_.mouseY + 14.f, 6.f, std::max(6.f, in_.windowHeight - ph - 6.f));
        canvas_->pushLayer(210);
        canvas_->shadowRect(px, py, pw, ph, 5.f, 8.f, 0.35f);
        canvas_->roundedRect(px, py, pw, ph, theme_.headerBg, 0.94f, 5.f, 1.4f, theme_.accent, 0.90f);
        canvas_->textAligned(px + 10.f, py, pw - 20.f, ph, txt, fitScale(txt, sc, pw - 20.f),
                             theme_.accent, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
        canvas_->popLayer();
    }

    if (in_.mouseReleased || !in_.mouseDown) {
        activeId_ = 0;
        dragCandidateId_ = 0;
        dragActive_ = false;
    }
    if (in_.mouseRightReleased || !in_.mouseRightDown)
        rightActiveId_ = 0;
    if (hotId_ != 0 && hotId_ != prevHotId_ && activeId_ == 0)
        emitSound(UiSoundEvent::Hover);

    if (modalActiveThisFrame_ || popupActiveThisFrame_ || openDropdownId_ != 0 ||
        openMenuId_ != 0 || openColorPickerId_ != 0)
        wantsEscape_ = true;
    if (modalActiveThisFrame_) {
        wantMouse_ = true;
        wantKeyboard_ = true;
    }
    if (!wantMouse_) {
        for (const auto &r : currentHitRects_) {
            if (r.contains(in_.mouseX, in_.mouseY)) {
                wantMouse_ = true;
                break;
            }
        }
    }
    prevMouseX_ = in_.mouseX;
    prevMouseY_ = in_.mouseY;
    prevHitRects_ = currentHitRects_;
    canvas_ = nullptr;
}

bool UiContext::wantsMouseAt(float x, float y) const {
    if (activeId_ != 0 || rightActiveId_ != 0 || modalActiveThisFrame_ || openDropdownId_ != 0 ||
        openMenuId_ != 0 || openColorPickerId_ != 0)
        return true;
    for (const auto &r : prevHitRects_) {
        if (r.contains(x, y))
            return true;
    }
    return false;
}

void UiContext::registerHitRect(UiRect r) {
    currentHitRects_.push_back(r);
    if (r.contains(in_.mouseX, in_.mouseY))
        wantMouse_ = true;
}

void UiContext::pushTheme(const UiTheme &theme) {
    themeStack_.push_back(theme_);
    theme_ = theme;
}

void UiContext::popTheme() {
    if (!themeStack_.empty()) {
        theme_ = std::move(themeStack_.back());
        themeStack_.pop_back();
    }
}

void UiContext::pushFont(FontAssetPtr font, float fontScale) {
    UiTheme next = theme_;
    next.font = std::move(font);
    next.fontScale = fontScale;
    pushTheme(next);
}

void UiContext::pushAccent(Vec3 accent) {
    UiTheme next = theme_;
    next.accent = accent;
    next.accentDark = accent * 0.65f;
    pushTheme(next);
}

void UiContext::pushPanelAlpha(float alpha) {
    UiTheme next = theme_;
    next.panelAlpha = std::clamp(alpha, 0.f, 1.f);
    pushTheme(next);
}

void UiContext::pushCornerRadius(float radius) {
    UiTheme next = theme_;
    next.cornerRadius = std::max(0.f, radius);
    pushTheme(next);
}

void UiContext::pushId(std::string_view id) {
    UiId base = idStack_.empty() ? kFnvOffset : idStack_.back();
    idStack_.push_back(fnvMix(base ^ 0x517cc1b727220a95ull, id));
}

void UiContext::pushId(int id) {
    UiId base = idStack_.empty() ? kFnvOffset : idStack_.back();
    idStack_.push_back((base ^ static_cast<UiId>(id + 1)) * kFnvPrime);
}

void UiContext::popId() {
    if (!idStack_.empty())
        idStack_.pop_back();
}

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
            return r;
        }
        float w = explicitWidth > 0.f ? explicitWidth : c.contentWidth;
        UiRect r{c.cursorX, c.cursorY, w, height};
        c.cursorY += height + c.gap;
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

UiItemState UiContext::interact(std::string_view idStr, UiRect r, bool focusable) {
    UiItemState st;
    st.rect = r;
    if (!canvas_)
        return st;
    registerHitRect(r);
    const UiId id = makeId(idStr);
    bool focused = false;
    if (focusable) {
        int idx = widgetCounter_++;
        focused = isFocusedWidget(idx);
    }
    const bool hovered = pointerAllowed(r) && (activeId_ == 0 || activeId_ == id);
    if (hovered)
        hotId_ = id;
    if (hovered && in_.mousePressed)
        activeId_ = id;
    if (hovered && in_.mouseRightPressed)
        rightActiveId_ = id;

    st.hovered = hovered;
    st.focused = focused;
    st.pressed = hovered && in_.mousePressed;
    st.held = (activeId_ == id) && in_.mouseDown;
    st.released = (activeId_ == id) && in_.mouseReleased;
    st.clicked = (st.released && hovered) || (focused && in_.navAccept);
    st.rightClicked = (rightActiveId_ == id) && hovered && in_.mouseRightReleased;
    st.dragging = st.held && (std::abs(in_.mouseX - prevMouseX_) > 0.01f ||
                              std::abs(in_.mouseY - prevMouseY_) > 0.01f);
    if (st.held) {
        st.dragDeltaX = in_.mouseX - prevMouseX_;
        st.dragDeltaY = in_.mouseY - prevMouseY_;
    }

    lastWidgetId_ = id;
    lastWidgetHovered_ = hovered;
    return st;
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

    // Propagate consumed height to enclosing container for nested stacks/grids.
    if (!containers_.empty()) {
        if (c.kind == LayoutKind::VStack) {
            float usedH = std::max(0.f, c.cursorY - c.startY);
            if (usedH > c.gap)
                usedH -= c.gap;
            advanceCursor(usedH);
        } else if (c.kind == LayoutKind::HStack) {
            float usedH = c.maxRowItemH > 0.f ? c.maxRowItemH : c.rowHeight;
            advanceCursor(usedH);
        } else if (c.kind == LayoutKind::Grid) {
            int rowsUsed = (c.gridIndex + c.gridCols - 1) / c.gridCols;
            float usedH = rowsUsed > 0 ? (float(rowsUsed) * c.gridCellH +
                                          float(std::max(0, rowsUsed - 1)) * c.gap)
                                       : 0.f;
            advanceCursor(usedH);
        }
    }
    popId();
}

void UiContext::endPanel() { closeContainer(LayoutKind::Panel); }

bool UiContext::beginVStack(std::string_view id, float gap, float padding) {
    if (!canvas_)
        return false;
    pushId(id);
    float sx = containers_.empty() ? 16.f : containers_.back().cursorX;
    float sy = containers_.empty() ? 16.f : containers_.back().cursorY;
    float w = containers_.empty() ? 240.f : containers_.back().contentWidth;
    if (!rows_.empty()) {
        UiRect cell = nextRect(0.f);
        sx = cell.x;
        sy = cell.y;
        w = cell.w;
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
    ContainerFrame f;
    f.kind = LayoutKind::HStack;
    f.bounds = {sx, sy, w, height};
    f.startX = sx + padding;
    f.startY = sy + padding;
    f.cursorX = f.startX;
    f.cursorY = f.startY;
    f.contentWidth = std::max(0.f, w - 2.f * padding);
    f.gap = gap >= 0.f ? gap : theme_.spacing;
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
    float sx = containers_.empty() ? 16.f : containers_.back().cursorX;
    float sy = containers_.empty() ? 16.f : containers_.back().cursorY;
    float w = containers_.empty() ? 240.f : containers_.back().contentWidth;
    float g = gap >= 0.f ? gap : theme_.spacing;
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

    canvas_->pushLayer(kModalLayer);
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

    canvas_->pushLayer(kPopupLayer);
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

void UiContext::sectionHeader(std::string_view title) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(1.3f);
    const float h = std::max(18.f, HudCanvas::measureTextHeight(sc, theme_.font) + 6.f);
    UiRect r = nextRect(h, 0.f, HudCanvas::measureTextWidth(title, sc, theme_.font) + 8.f);
    float scale = fitScale(title, sc, r.w, 0.9f);
    canvas_->textAligned(r.x, r.y, r.w, r.h, std::string(title), scale, theme_.accent,
                         TextAlign::Start, TextAlign::Center, 0.95f, theme_.font);
}

void UiContext::label(std::string_view text, float scale, bool muted) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(scale);
    const float intrinsicW = HudCanvas::measureTextWidth(text, sc, theme_.font) + 4.f;
    UiRect r = nextRect(HudCanvas::measureTextHeight(sc, theme_.font) + 6.f, 0.f, intrinsicW);
    float fit = fitScale(text, sc, r.w, 0.9f);
    canvas_->textAligned(r.x, r.y, r.w, r.h, std::string(text), fit,
                         muted ? theme_.muted : theme_.text, TextAlign::Start, TextAlign::Center,
                         1.f, theme_.font);
}

void UiContext::wrappedText(std::string_view text, float scale, bool muted) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(scale);
    const float availW = containers_.empty() ? 240.f : containers_.back().contentWidth;
    auto lines = HudCanvas::wrapText(text, availW, sc, theme_.font);
    if (lines.empty())
        return;
    const float lineH = HudCanvas::measureTextHeight(sc, theme_.font);
    const float totalH = float(lines.size()) * lineH + float(lines.size() - 1) * 4.f + 4.f;
    UiRect r = nextRect(totalH, 0.f, availW);
    canvas_->textWrapped(r.x, r.y + 2.f, r.w, text, sc, muted ? theme_.muted : theme_.text, 1.f,
                         theme_.font, 4.f);
}

void UiContext::valueRow(std::string_view key, std::string_view value, Vec3 valueColor) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(1.35f);
    const float h = std::max(20.f, HudCanvas::measureTextHeight(sc, theme_.font) + 6.f);
    UiRect r = nextRect(h);
    float leftW = r.w * 0.52f;
    float rightW = r.w * 0.45f;
    canvas_->textAligned(r.x, r.y, leftW, r.h, std::string(key), fitScale(key, sc, leftW),
                         theme_.muted, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    canvas_->textAligned(r.x + r.w - rightW, r.y, rightW, r.h, std::string(value),
                         fitScale(value, sc, rightW), valueColor, TextAlign::End,
                         TextAlign::Center, 1.f, theme_.font);
}

void UiContext::badge(std::string_view text, Vec3 bgColor, Vec3 textColor) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(1.15f);
    const float tw = HudCanvas::measureTextWidth(text, sc, theme_.font);
    const float th = HudCanvas::measureTextHeight(sc, theme_.font);
    const float w = tw + 16.f;
    const float h = std::max(20.f, th + 8.f);
    UiRect r = nextRect(h, inHStack() ? w : w, w);
    canvas_->roundedRect(r.x, r.y, r.w, r.h, bgColor, 0.96f, r.h * 0.5f);
    canvas_->textAligned(r.x, r.y, r.w, r.h, std::string(text), fitScale(text, sc, r.w - 8.f),
                         textColor, TextAlign::Center, TextAlign::Center, 1.f, theme_.font);
}

bool UiContext::button(std::string_view label, float width, bool highlighted) {
    const float sc = activeTextScale(1.35f);
    const float intrinsicW = HudCanvas::measureTextWidth(label, sc, theme_.font) + 26.f;
    return buttonAt(label, nextRect(effectiveRowHeight(), width, intrinsicW), label, highlighted);
}

bool UiContext::buttonAt(std::string_view idStr, UiRect r, std::string_view label,
                         bool highlighted) {
    if (!canvas_)
        return false;
    auto st = interact(idStr, r, true);

    Vec3 bg = highlighted ? theme_.accentDark : theme_.controlBg;
    Vec3 border = (st.hovered || st.focused || highlighted) ? theme_.accent : theme_.border;
    float borderA = (st.hovered || st.focused || highlighted) ? 0.85f : theme_.borderAlpha;
    if (st.held && st.hovered)
        bg = highlighted ? theme_.accent : theme_.controlActive;
    else if (st.hovered || st.focused)
        bg = highlighted ? theme_.accent : theme_.controlHover;

    float innerW = std::max(8.f, r.w - 14.f);
    float sc = activeTextScale(1.35f);
    float textScale = fitScale(label, sc, innerW, 0.9f);

    canvas_->roundedRect(r.x, r.y, r.w, r.h, bg, 0.94f, theme_.cornerRadius, 1.2f, border, borderA);
    canvas_->textAligned(r.x + 7.f, r.y, innerW, r.h, std::string(label), textScale,
                         (highlighted && (st.hovered || st.held)) ? Vec3{.06, .07, .08}
                                                                  : theme_.text,
                         TextAlign::Center, TextAlign::Center, 1.f, theme_.font);

    if (st.clicked)
        emitSound(UiSoundEvent::Click);
    return st.clicked;
}

bool UiContext::toggle(std::string_view label, bool &value) {
    const float sc = activeTextScale(1.35f);
    const float intrinsicW = HudCanvas::measureTextWidth(label, sc, theme_.font) + 64.f;
    return toggleAt(label, nextRect(effectiveRowHeight(), 0.f, intrinsicW), label, value);
}

bool UiContext::toggleAt(std::string_view idStr, UiRect r, std::string_view label, bool &value) {
    if (!canvas_)
        return false;
    auto st = interact(idStr, r, true);
    bool changed = st.clicked || (st.focused && (in_.navLeft || in_.navRight));
    if (changed) {
        value = !value;
        emitSound(UiSoundEvent::Toggle);
    }

    if (st.hovered || st.focused)
        canvas_->roundedRect(r.x - 4.f, r.y, r.w + 8.f, r.h, theme_.controlHover, 0.45f, 5.f);

    const float pillW = 46.f, pillH = 20.f;
    const float labelMaxW = std::max(12.f, r.w - pillW - 10.f);
    const float sc = activeTextScale(1.35f);
    canvas_->textAligned(r.x, r.y, labelMaxW, r.h, std::string(label), fitScale(label, sc, labelMaxW),
                         theme_.text, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);

    const float px = r.x + r.w - pillW;
    const float py = r.y + (r.h - pillH) * 0.5f;
    Vec3 pillBg = value ? theme_.accent : theme_.controlBg;
    canvas_->roundedRect(px, py, pillW, pillH, pillBg, 0.96f, pillH * 0.5f, 1.1f,
                         value ? theme_.accent : theme_.border, value ? 0.9f : 0.3f);
    const float knobSize = pillH - 4.f;
    const float kx = value ? (px + pillW - knobSize - 2.f) : (px + 2.f);
    canvas_->roundedRect(kx, py + 2.f, knobSize, knobSize, {.97, .98, .96}, 1.f, knobSize * 0.5f);
    return changed;
}

bool UiContext::checkbox(std::string_view label, bool &value) {
    if (!canvas_)
        return false;
    const float sc = activeTextScale(1.35f);
    const float intrinsicW = HudCanvas::measureTextWidth(label, sc, theme_.font) + 34.f;
    UiRect r = nextRect(effectiveRowHeight(), 0.f, intrinsicW);
    auto st = interact(label, r, true);
    if (st.clicked) {
        value = !value;
        emitSound(UiSoundEvent::Toggle);
    }
    const float boxS = 18.f;
    const float by = r.y + (r.h - boxS) * 0.5f;
    canvas_->roundedRect(r.x, by, boxS, boxS, value ? theme_.accent : theme_.controlBg, 0.95f, 4.f,
                         1.2f, (st.hovered || st.focused || value) ? theme_.accent : theme_.border,
                         (st.hovered || st.focused || value) ? 0.9f : theme_.borderAlpha);
    if (value)
        canvas_->icon(r.x + 3.5f, by + 3.5f, UiIcon::Check, 1.8f, {.06, .07, .08}, 1.f);
    const float labelW = std::max(10.f, r.w - boxS - 10.f);
    canvas_->textAligned(r.x + boxS + 8.f, r.y, labelW, r.h, std::string(label),
                         fitScale(label, sc, labelW), theme_.text, TextAlign::Start,
                         TextAlign::Center, 1.f, theme_.font);
    return st.clicked;
}

bool UiContext::radioButton(std::string_view label, int &current, int optionValue) {
    if (!canvas_)
        return false;
    const float sc = activeTextScale(1.35f);
    const float intrinsicW = HudCanvas::measureTextWidth(label, sc, theme_.font) + 34.f;
    UiRect r = nextRect(effectiveRowHeight(), 0.f, intrinsicW);
    auto st = interact(label, r, true);
    bool changed = false;
    if (st.clicked && current != optionValue) {
        current = optionValue;
        changed = true;
        emitSound(UiSoundEvent::Toggle);
    }
    const bool selected = (current == optionValue);
    const float rad = 9.f;
    const float cx = r.x + rad;
    const float cy = r.y + r.h * 0.5f;
    canvas_->circle(cx, cy, rad, theme_.controlBg, 0.95f, 1.4f,
                    (st.hovered || st.focused || selected) ? theme_.accent : theme_.border,
                    (st.hovered || st.focused || selected) ? 0.9f : theme_.borderAlpha);
    if (selected)
        canvas_->circle(cx, cy, rad * 0.48f, theme_.accent, 1.f);
    const float labelW = std::max(10.f, r.w - rad * 2.f - 10.f);
    canvas_->textAligned(r.x + rad * 2.f + 8.f, r.y, labelW, r.h, std::string(label),
                         fitScale(label, sc, labelW), theme_.text, TextAlign::Start,
                         TextAlign::Center, 1.f, theme_.font);
    return changed;
}

bool UiContext::slider(std::string_view label, float &value, float minVal, float maxVal,
                       const char *fmt, float step) {
    const float h = std::max(34.f, effectiveRowHeight() + 6.f);
    return sliderAt(label, nextRect(h, 0.f, 180.f), label, value, minVal, maxVal, fmt, step);
}

bool UiContext::sliderAt(std::string_view idStr, UiRect r, std::string_view label, float &value,
                         float minVal, float maxVal, const char *fmt, float step) {
    if (!canvas_ || maxVal <= minVal)
        return false;
    auto st = interact(idStr, r, true);

    constexpr float kThumbPad = 7.f;
    const float trackX = r.x + kThumbPad;
    const float trackW = std::max(1.f, r.w - 2.f * kThumbPad);
    const float trackY = r.y + r.h - 10.f;
    const float trackH = 6.f;

    const float oldVal = value;
    if (st.held) {
        float t = std::clamp((in_.mouseX - trackX) / trackW, 0.f, 1.f);
        value = minVal + t * (maxVal - minVal);
        if (step > 0.f)
            value = std::round((value - minVal) / step) * step + minVal;
        value = std::clamp(value, minVal, maxVal);
    } else if (st.hovered && std::abs(in_.scrollY) > 1e-4f) {
        float delta = step > 0.f ? step : (maxVal - minVal) * 0.05f;
        value = std::clamp(value + (in_.scrollY > 0.f ? delta : -delta), minVal, maxVal);
        widgetConsumedScroll_ = true;
    } else if (st.focused && (in_.navLeft || in_.navRight)) {
        float delta = step > 0.f ? step : (maxVal - minVal) * 0.05f;
        value = std::clamp(value + (in_.navRight ? delta : -delta), minVal, maxVal);
    }

    const std::string valStr = formatSliderValue(value, fmt, "%.2f");

    const float sc = activeTextScale(1.35f);
    const float topH = std::max(16.f, r.h - 16.f);
    const float labelW = r.w * 0.66f;
    const float valW = r.w * 0.32f;
    canvas_->textAligned(r.x, r.y, labelW, topH, std::string(label), fitScale(label, sc, labelW),
                         (st.hovered || st.held || st.focused) ? theme_.text : theme_.muted,
                         TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    canvas_->textAligned(r.x + r.w - valW, r.y, valW, topH, valStr, fitScale(valStr, sc, valW),
                         theme_.accent, TextAlign::End, TextAlign::Center, 1.f, theme_.font);

    const float norm = std::clamp((value - minVal) / (maxVal - minVal), 0.f, 1.f);
    canvas_->roundedRect(trackX, trackY, trackW, trackH, theme_.controlBg, 0.95f, 3.f, 1.f,
                         theme_.border, 0.22f);
    if (norm * trackW > 1.f)
        canvas_->roundedRect(trackX, trackY, norm * trackW, trackH, theme_.accent, 0.95f, 3.f);

    const float thumbR = (st.hovered || st.held || st.focused) ? 6.5f : 5.5f;
    const float cx = trackX + norm * trackW;
    const float cy = trackY + trackH * 0.5f;
    canvas_->roundedRect(cx - thumbR, cy - thumbR, thumbR * 2.f, thumbR * 2.f, {.97, .98, .96}, 1.f,
                         thumbR, 1.2f, theme_.accentDark, 0.9f);

    const bool changed = std::abs(value - oldVal) > 1e-6f;
    lastEditStarted_ = st.pressed || (changed && !st.held);
    lastEditFinished_ = st.released || (changed && !st.held);
    if (changed)
        emitSound(UiSoundEvent::Slider);
    return changed;
}

bool UiContext::cycle(std::string_view label, int &index,
                      std::span<const std::string_view> options) {
    return cycleAt(label, nextRect(effectiveRowHeight(), 0.f, 200.f), label, index, options);
}

bool UiContext::cycleAt(std::string_view idStr, UiRect r, std::string_view label, int &index,
                        std::span<const std::string_view> options) {
    if (!canvas_ || options.empty())
        return false;
    registerHitRect(r);
    const int count = int(options.size());
    index = ((index % count) + count) % count;

    const UiId id = makeId(idStr);
    int idx = widgetCounter_++;
    bool focused = isFocusedWidget(idx);

    const float ctrlW = std::min(190.f, r.w * 0.52f);
    const UiRect ctrl{r.x + r.w - ctrlW, r.y + 1.f, ctrlW, r.h - 2.f};
    const UiRect leftBtn{ctrl.x, ctrl.y, 24.f, ctrl.h};

    const bool hovered = pointerAllowed(ctrl) && (activeId_ == 0 || activeId_ == id);
    if (hovered)
        hotId_ = id;
    if (hovered && in_.mousePressed)
        activeId_ = id;

    int delta = 0;
    if (activeId_ == id && hovered && in_.mouseReleased)
        delta = leftBtn.contains(in_.mouseX, in_.mouseY) ? -1 : 1;
    else if (hovered && std::abs(in_.scrollY) > 1e-4f) {
        delta = in_.scrollY > 0.f ? 1 : -1;
        widgetConsumedScroll_ = true;
    } else if (focused) {
        if (in_.navLeft)
            delta = -1;
        else if (in_.navRight || in_.navAccept)
            delta = 1;
    }

    if (delta != 0) {
        index = ((index + delta) % count + count) % count;
        emitSound(UiSoundEvent::Click);
    }

    const float sc = activeTextScale(1.35f);
    const float labelW = std::max(12.f, r.w - ctrlW - 8.f);
    canvas_->textAligned(r.x, r.y, labelW, r.h, std::string(label), fitScale(label, sc, labelW),
                         theme_.text, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    canvas_->roundedRect(ctrl.x, ctrl.y, ctrl.w, ctrl.h,
                         (hovered || focused) ? theme_.controlHover : theme_.controlBg, 0.94f, 5.f,
                         1.1f, (hovered || focused) ? theme_.accent : theme_.border,
                         (hovered || focused) ? 0.75f : theme_.borderAlpha);
    canvas_->icon(leftBtn.x + 7.f, leftBtn.y + (leftBtn.h - 10.f) * 0.5f, UiIcon::ChevronLeft,
                  1.3f, theme_.muted, 0.95f);
    canvas_->icon(ctrl.x + ctrl.w - 17.f, ctrl.y + (ctrl.h - 10.f) * 0.5f, UiIcon::ChevronRight,
                  1.3f, theme_.muted, 0.95f);
    const float valW = std::max(10.f, ctrl.w - 44.f);
    const std::string_view opt = options[size_t(index)];
    canvas_->textAligned(ctrl.x + 22.f, ctrl.y, valW, ctrl.h, std::string(opt),
                         fitScale(opt, sc, valW), theme_.accent, TextAlign::Center,
                         TextAlign::Center, 1.f, theme_.font);

    lastWidgetId_ = id;
    lastWidgetHovered_ = hovered;
    return delta != 0;
}

bool UiContext::dropdown(std::string_view idStr, std::string_view label, int &index,
                         std::span<const std::string_view> options) {
    if (!canvas_ || options.empty())
        return false;
    const int count = int(options.size());
    index = ((index % count) + count) % count;

    const float rowH = effectiveRowHeight();
    UiRect r = nextRect(rowH, 0.f, 200.f);
    const float ctrlW = label.empty() ? r.w : std::min(190.f, r.w * 0.55f);
    const UiRect ctrl{r.x + r.w - ctrlW, r.y + 1.f, ctrlW, r.h - 2.f};

    const UiId dropId = makeId(idStr);
    const bool isOpen = (openDropdownId_ == dropId);

    const float sc = activeTextScale(1.35f);
    if (!label.empty()) {
        const float labelW = std::max(12.f, r.w - ctrlW - 8.f);
        canvas_->textAligned(r.x, r.y, labelW, r.h, std::string(label), fitScale(label, sc, labelW),
                             theme_.text, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }

    auto headerSt = interact(idStr, ctrl, true);
    if (headerSt.clicked) {
        openDropdownId_ = isOpen ? 0 : dropId;
        openDropdownRect_ = ctrl;
        emitSound(UiSoundEvent::Click);
    }

    canvas_->roundedRect(ctrl.x, ctrl.y, ctrl.w, ctrl.h,
                         (headerSt.hovered || isOpen) ? theme_.controlHover : theme_.controlBg,
                         0.95f, theme_.cornerRadius, 1.1f,
                         (headerSt.hovered || headerSt.focused || isOpen) ? theme_.accent
                                                                          : theme_.border,
                         (headerSt.hovered || headerSt.focused || isOpen) ? 0.85f
                                                                          : theme_.borderAlpha);
    const float valW = std::max(10.f, ctrl.w - 28.f);
    canvas_->textAligned(ctrl.x + 8.f, ctrl.y, valW, ctrl.h, std::string(options[size_t(index)]),
                         fitScale(options[size_t(index)], sc, valW), theme_.accent,
                         TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    canvas_->icon(ctrl.x + ctrl.w - 16.f, ctrl.y + (ctrl.h - 9.f) * 0.5f,
                  isOpen ? UiIcon::ChevronUp : UiIcon::ChevronDown, 1.3f, theme_.muted, 0.95f);

    bool changed = false;
    if (openDropdownId_ == dropId) {
        wantsEscape_ = true;
        const float itemH = effectiveRowHeight(26.f);
        const float listH = float(count) * itemH + 8.f;
        float py = ctrl.y + ctrl.h + 4.f;
        if (py + listH > in_.windowHeight - 8.f && ctrl.y - listH - 4.f >= 8.f)
            py = ctrl.y - listH - 4.f;
        UiRect listRect{ctrl.x, py, ctrl.w, listH};

        if (!hostBlocked_ &&
            (in_.keyEscape ||
             (in_.mousePressed && !listRect.contains(in_.mouseX, in_.mouseY) &&
              !ctrl.contains(in_.mouseX, in_.mouseY)))) {
            openDropdownId_ = 0;
            return false;
        }

        canvas_->pushLayer(kPopupLayer);
        ++activePopupDepth_;
        registerHitRect(listRect);
        canvas_->shadowRect(listRect.x, listRect.y, listRect.w, listRect.h, 6.f, 10.f, 0.40f);
        canvas_->roundedRect(listRect.x, listRect.y, listRect.w, listRect.h, theme_.panelBg, 0.98f,
                             theme_.cornerRadius, 1.1f, theme_.accent, 0.65f);
        pushId(idStr);
        for (int i = 0; i < count; ++i) {
            UiRect ir{listRect.x + 4.f, listRect.y + 4.f + float(i) * itemH, listRect.w - 8.f,
                      itemH};
            pushId(i);
            auto ist = interact("opt", ir, false);
            popId();
            const bool selected = (i == index);
            if (ist.hovered || selected) {
                canvas_->roundedRect(ir.x, ir.y, ir.w, ir.h,
                                     ist.hovered ? theme_.controlHover : theme_.headerBg, 0.95f,
                                     4.f);
            }
            canvas_->textAligned(ir.x + 8.f, ir.y, std::max(8.f, ir.w - 16.f), ir.h,
                                 std::string(options[size_t(i)]),
                                 fitScale(options[size_t(i)], sc, ir.w - 16.f),
                                 selected ? theme_.accent : theme_.text, TextAlign::Start,
                                 TextAlign::Center, 1.f, theme_.font);
            if (ist.clicked) {
                if (index != i) {
                    index = i;
                    changed = true;
                }
                openDropdownId_ = 0;
                emitSound(UiSoundEvent::Click);
            }
        }
        popId();
        --activePopupDepth_;
        canvas_->popLayer();
    }
    return changed;
}

bool UiContext::tabs(std::string_view idStr, int &activeTab,
                     std::span<const std::string_view> labels) {
    if (!canvas_ || labels.empty())
        return false;
    pushId(idStr);
    UiRect bar = nextRect(effectiveRowHeight(30.f));
    registerHitRect(bar);
    const float tabW = (bar.w - 4.f * float(labels.size() - 1)) / float(labels.size());
    const float sc = activeTextScale(1.35f);
    bool changed = false;
    for (int i = 0; i < int(labels.size()); ++i) {
        UiRect tr{bar.x + float(i) * (tabW + 4.f), bar.y, tabW, bar.h};
        UiId id = makeId(labels[size_t(i)]);
        bool hovered = pointerAllowed(tr) && (activeId_ == 0 || activeId_ == id);
        if (hovered)
            hotId_ = id;
        if (hovered && in_.mousePressed)
            activeId_ = id;
        if (activeId_ == id && hovered && in_.mouseReleased) {
            if (activeTab != i) {
                activeTab = i;
                changed = true;
                emitSound(UiSoundEvent::Click);
            }
        }
        bool active = activeTab == i;
        canvas_->roundedRect(tr.x, tr.y, tr.w, tr.h,
                             active ? theme_.headerBg
                                    : (hovered ? theme_.controlHover : theme_.controlBg),
                             0.95f, 5.f, 1.f, active ? theme_.accent : theme_.border,
                             active ? 0.85f : 0.18f);
        if (active)
            canvas_->rect(tr.x + 6.f, tr.y + tr.h - 2.5f, std::max(0.f, tr.w - 12.f), 2.5f,
                          theme_.accent, 1.f);
        float innerW = std::max(8.f, tr.w - 8.f);
        canvas_->textAligned(tr.x + 4.f, tr.y, innerW, tr.h, std::string(labels[size_t(i)]),
                             fitScale(labels[size_t(i)], sc, innerW),
                             active ? theme_.accent : theme_.text, TextAlign::Center,
                             TextAlign::Center, 1.f, theme_.font);
    }
    popId();
    return changed;
}

bool UiContext::textInput(std::string_view idStr, std::string_view label, std::string &value,
                          std::size_t maxLen, std::string_view placeholder) {
    if (!canvas_)
        return false;
    const float rowH = effectiveRowHeight();
    UiRect r = nextRect(rowH, 0.f, 220.f);
    const float fieldW = label.empty() ? r.w : std::max(90.f, r.w * 0.58f);
    const UiRect field{r.x + r.w - fieldW, r.y + 1.f, fieldW, r.h - 2.f};
    const float sc = activeTextScale(1.35f);

    if (!label.empty()) {
        const float labelW = std::max(12.f, r.w - fieldW - 8.f);
        canvas_->textAligned(r.x, r.y, labelW, r.h, std::string(label), fitScale(label, sc, labelW),
                             theme_.text, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }

    const UiId id = makeId(idStr);
    auto st = interact(idStr, field, true);
    bool isFocused = (focusedTextId_ == id);

    if (st.pressed) {
        focusedTextId_ = id;
        isFocused = true;
        caretPos_ = value.size();
        textSelectAll_ = false;
        caretBlink_ = 0.f;
    } else if (isFocused && in_.mousePressed && !field.contains(in_.mouseX, in_.mouseY)) {
        focusedTextId_ = 0;
        isFocused = false;
        textSelectAll_ = false;
    }

    bool modified = false;
    if (isFocused && !hostBlocked_) {
        caretPos_ = std::min(caretPos_, value.size());

        if (in_.keyEscape) {
            focusedTextId_ = 0;
            isFocused = false;
            textSelectAll_ = false;
        } else if (in_.keyEnter) {
            lastTextCommitted_ = true;
            focusedTextId_ = 0;
            isFocused = false;
            textSelectAll_ = false;
        } else {
            wantKeyboard_ = true;
            wantsEscape_ = true;
            if (in_.keySelectAll)
                textSelectAll_ = !value.empty();
            if (in_.keyCopy && in_.onSetClipboard && !value.empty())
                in_.onSetClipboard(value);
            if (in_.keyPaste && !in_.clipboardText.empty()) {
                if (textSelectAll_) {
                    value.clear();
                    caretPos_ = 0;
                    textSelectAll_ = false;
                }
                for (char ch : in_.clipboardText) {
                    if (ch >= 0x20 && ch <= 0x7E && value.size() < maxLen) {
                        value.insert(value.begin() + std::ptrdiff_t(caretPos_), ch);
                        ++caretPos_;
                        modified = true;
                    }
                }
            }
            if (!in_.textEntered.empty()) {
                if (textSelectAll_) {
                    value.clear();
                    caretPos_ = 0;
                    textSelectAll_ = false;
                }
                for (char ch : in_.textEntered) {
                    if (ch >= 0x20 && ch <= 0x7E && value.size() < maxLen) {
                        value.insert(value.begin() + std::ptrdiff_t(caretPos_), ch);
                        ++caretPos_;
                        modified = true;
                        caretBlink_ = 0.f;
                    }
                }
            }
            if (in_.keyBackspace) {
                if (textSelectAll_) {
                    value.clear();
                    caretPos_ = 0;
                    textSelectAll_ = false;
                    modified = true;
                } else if (caretPos_ > 0 && !value.empty()) {
                    value.erase(value.begin() + std::ptrdiff_t(caretPos_ - 1));
                    --caretPos_;
                    modified = true;
                }
                caretBlink_ = 0.f;
            }
            if (in_.keyDelete) {
                if (textSelectAll_) {
                    value.clear();
                    caretPos_ = 0;
                    textSelectAll_ = false;
                    modified = true;
                } else if (caretPos_ < value.size()) {
                    value.erase(value.begin() + std::ptrdiff_t(caretPos_));
                    modified = true;
                }
                caretBlink_ = 0.f;
            }
            if (in_.navLeft && caretPos_ > 0) {
                --caretPos_;
                textSelectAll_ = false;
                caretBlink_ = 0.f;
            }
            if (in_.navRight && caretPos_ < value.size()) {
                ++caretPos_;
                textSelectAll_ = false;
                caretBlink_ = 0.f;
            }
            if (in_.keyHome) {
                caretPos_ = 0;
                textSelectAll_ = false;
            }
            if (in_.keyEnd) {
                caretPos_ = value.size();
                textSelectAll_ = false;
            }
        }
    }

    canvas_->roundedRect(field.x, field.y, field.w, field.h,
                         isFocused ? theme_.headerBg : theme_.controlBg, 0.96f,
                         theme_.cornerRadius, isFocused ? 1.5f : 1.1f,
                         (isFocused || st.hovered) ? theme_.accent : theme_.border,
                         (isFocused || st.hovered) ? 0.92f : theme_.borderAlpha);

    const float padX = 8.f;
    const float innerW = std::max(8.f, field.w - padX * 2.f);
    canvas_->pushClip(field.x + 4.f, field.y + 2.f, std::max(0.f, field.w - 8.f),
                      std::max(0.f, field.h - 4.f));
    if (isFocused && textSelectAll_ && !value.empty()) {
        float selW = std::min(innerW, HudCanvas::measureTextWidth(value, sc, theme_.font));
        canvas_->rect(field.x + padX, field.y + 4.f, selW, field.h - 8.f, theme_.accent, 0.30f);
    }
    if (value.empty() && !placeholder.empty()) {
        canvas_->textAligned(field.x + padX, field.y, innerW, field.h, std::string(placeholder), sc,
                             theme_.muted, TextAlign::Start, TextAlign::Center, 0.72f,
                             theme_.font);
    } else if (!value.empty()) {
        canvas_->textAligned(field.x + padX, field.y, innerW, field.h, value, sc, theme_.text,
                             TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }
    if (isFocused && caretBlink_ < 0.55f) {
        std::string_view prefix(value.data(), std::min(caretPos_, value.size()));
        float cx = field.x + padX + HudCanvas::measureTextWidth(prefix, sc, theme_.font) + 1.f;
        canvas_->rect(cx, field.y + 5.f, 1.5f, std::max(4.f, field.h - 10.f), theme_.accent, 1.f);
    }
    canvas_->popClip();

    return modified;
}

void UiContext::image(TextureImagePtr texture, float w, float h, float radius, Vec3 tint,
                      float alpha) {
    if (!canvas_)
        return;
    UiRect r = nextRect(h, w, w);
    if (texture && texture->valid())
        canvas_->image(r.x, r.y, r.w, r.h, std::move(texture), tint, alpha, radius);
    else
        canvas_->roundedRect(r.x, r.y, r.w, r.h, theme_.controlBg, 0.8f * alpha, radius, 1.f,
                             theme_.border, 0.3f);
}

bool UiContext::imageButton(std::string_view idStr, TextureImagePtr texture, float w, float h,
                            std::string_view caption, bool selected, float radius) {
    if (!canvas_)
        return false;
    UiRect r = nextRect(h, w, w);
    auto st = interact(idStr, r, true);

    Vec3 bg = selected ? theme_.accentDark : theme_.controlBg;
    if (st.held && st.hovered)
        bg = theme_.controlActive;
    else if (st.hovered || st.focused)
        bg = theme_.controlHover;
    Vec3 border = (st.hovered || st.focused || selected) ? theme_.accent : theme_.border;
    float borderA = (st.hovered || st.focused || selected) ? 0.92f : theme_.borderAlpha;

    canvas_->roundedRect(r.x, r.y, r.w, r.h, bg, 0.94f, radius, 1.4f, border, borderA);
    const float sc = activeTextScale(1.15f);
    const float capH = caption.empty() ? 0.f
                                       : (HudCanvas::measureTextHeight(sc, theme_.font) + 6.f);
    const float pad = 4.f;
    const float imgW = std::max(0.f, r.w - pad * 2.f);
    const float imgH = std::max(0.f, r.h - pad * 2.f - capH);
    if (texture && texture->valid() && imgW > 1.f && imgH > 1.f) {
        canvas_->image(r.x + pad, r.y + pad, imgW, imgH, std::move(texture), {1, 1, 1}, 1.f,
                       std::max(0.f, radius - 2.f));
    }
    if (!caption.empty()) {
        canvas_->textAligned(r.x + 4.f, r.y + r.h - capH, std::max(8.f, r.w - 8.f), capH,
                             std::string(caption), fitScale(caption, sc, r.w - 8.f), theme_.text,
                             TextAlign::Center, TextAlign::Center, 1.f, theme_.font);
    }
    if (st.clicked)
        emitSound(UiSoundEvent::Click);
    return st.clicked;
}

void UiContext::progressBar(std::string_view label, float fraction01, Vec3 fillColor,
                            std::string_view overlayText) {
    if (!canvas_)
        return;
    const float sc = activeTextScale(1.25f);
    const bool hasLabel = !label.empty();
    const float topH = hasLabel ? (HudCanvas::measureTextHeight(sc, theme_.font) + 4.f) : 0.f;
    const float barH = std::max(16.f, HudCanvas::measureTextHeight(sc, theme_.font) + 6.f);
    UiRect r = nextRect(topH + barH, 0.f, 180.f);
    if (hasLabel) {
        canvas_->textAligned(r.x, r.y, r.w, topH, std::string(label), fitScale(label, sc, r.w),
                             theme_.muted, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }
    const float by = r.y + topH;
    const float f = std::clamp(fraction01, 0.f, 1.f);
    const float rad = std::min(theme_.cornerRadius, barH * 0.5f);
    canvas_->roundedRect(r.x, by, r.w, barH, theme_.controlBg, 0.92f, rad, 1.f, theme_.border,
                         0.22f);
    if (r.w * f > 1.f)
        canvas_->roundedRect(r.x, by, r.w * f, barH, fillColor, 0.95f, rad);
    if (!overlayText.empty()) {
        canvas_->textAligned(r.x + 4.f, by, std::max(8.f, r.w - 8.f), barH,
                             std::string(overlayText), fitScale(overlayText, sc, r.w - 8.f),
                             theme_.text, TextAlign::Center, TextAlign::Center, 1.f, theme_.font);
    }
}

void UiContext::radialGauge(std::string_view idStr, float radius, float fraction01, Vec3 fillColor,
                            std::string_view centerText) {
    if (!canvas_ || radius <= 2.f)
        return;
    const float dim = radius * 2.f;
    UiRect r = nextRect(dim, dim, dim);
    (void)idStr;
    const float cx = r.x + radius;
    const float cy = r.y + radius;
    const float innerR = std::max(1.f, radius * 0.70f);
    constexpr float kTwoPi = 6.28318530718f;
    canvas_->radialArc(cx, cy, radius, innerR, 0.f, kTwoPi, theme_.controlBg, 0.90f);
    const float f = std::clamp(fraction01, 0.f, 1.f);
    if (f > 0.001f)
        canvas_->radialArc(cx, cy, radius, innerR, 0.f, kTwoPi * f, fillColor, 0.98f);
    if (!centerText.empty()) {
        const float sc = activeTextScale(1.2f);
        canvas_->textAligned(r.x + 4.f, r.y, std::max(8.f, dim - 8.f), dim, std::string(centerText),
                             fitScale(centerText, sc, innerR * 1.8f), theme_.text,
                             TextAlign::Center, TextAlign::Center, 1.f, theme_.font);
    }
}

bool UiContext::collapsingHeader(std::string_view idStr, std::string_view label, bool &open) {
    if (!canvas_)
        return false;
    UiRect r = nextRect(effectiveRowHeight(26.f));
    auto st = interact(idStr, r, true);
    if (st.clicked) {
        open = !open;
        emitSound(UiSoundEvent::Click);
    }
    canvas_->roundedRect(r.x, r.y, r.w, r.h,
                         (st.hovered || st.focused) ? theme_.controlHover : theme_.headerBg, 0.94f,
                         theme_.cornerRadius, 1.f, open ? theme_.accent : theme_.border,
                         open ? 0.55f : theme_.borderAlpha);
    canvas_->icon(r.x + 8.f, r.y + (r.h - 9.f) * 0.5f,
                  open ? UiIcon::ChevronDown : UiIcon::ChevronRight, 1.3f,
                  open ? theme_.accent : theme_.muted, 1.f);
    const float sc = activeTextScale(1.35f);
    canvas_->textAligned(r.x + 24.f, r.y, std::max(8.f, r.w - 30.f), r.h, std::string(label),
                         fitScale(label, sc, r.w - 30.f), open ? theme_.accent : theme_.text,
                         TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    return open;
}

bool UiContext::keyBindButton(std::string_view idStr, std::string_view label,
                              const InputBinding &binding, bool listening) {
    if (!canvas_)
        return false;
    UiRect r = nextRect(effectiveRowHeight());
    const float btnW = std::min(150.f, r.w * 0.44f);
    UiRect btn{r.x + r.w - btnW, r.y + 1.f, btnW, r.h - 2.f};
    const float sc = activeTextScale(1.35f);
    const float labelW = std::max(12.f, r.w - btnW - 8.f);
    canvas_->textAligned(r.x, r.y, labelW, r.h, std::string(label), fitScale(label, sc, labelW),
                         theme_.text, TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    std::string cap = listening ? "PRESS KEY..." : binding.displayName();
    return buttonAt(idStr, btn, cap, listening);
}

void UiContext::tooltip(std::string_view text) {
    if (lastWidgetHovered_ && !text.empty()) {
        pendingTooltip_ = std::string(text);
        tooltipX_ = in_.mouseX;
        tooltipY_ = in_.mouseY;
    }
}

bool UiContext::beginMenuBar(float height) {
    if (!canvas_)
        return false;
    inMenuBar_ = true;
    menuBarX_ = 8.f;
    menuBarY_ = 0.f;
    menuBarH_ = std::max(22.f, height);
    UiRect bar{0.f, 0.f, in_.windowWidth, menuBarH_};
    registerHitRect(bar);
    canvas_->rect(bar.x, bar.y, bar.w, bar.h, theme_.headerBg, 0.98f);
    canvas_->rect(bar.x, bar.y + bar.h - 1.f, bar.w, 1.f, theme_.border,
                  std::max(0.22f, theme_.borderAlpha));
    return true;
}

void UiContext::endMenuBar() {
    if (!inMenuBar_)
        return;
    if (openMenuId_ != 0 && !menuOpenedThisFrame_) {
        if (in_.keyEscape ||
            (in_.mousePressed && in_.mouseY > menuBarH_ &&
             !activeMenuPopupRect_.contains(in_.mouseX, in_.mouseY))) {
            openMenuId_ = 0;
        }
    }
    inMenuBar_ = false;
}

bool UiContext::beginMenu(std::string_view idStr, std::string_view label) {
    if (!canvas_ || !inMenuBar_)
        return false;
    const float sc = activeTextScale(1.30f);
    const float tw = HudCanvas::measureTextWidth(label, sc, theme_.font);
    const float w = tw + 18.f;
    UiRect hdr{menuBarX_, menuBarY_ + 2.f, w, menuBarH_ - 4.f};
    menuBarX_ += w + 2.f;

    UiId mid = makeId(idStr);
    bool isOpen = (openMenuId_ == mid);
    auto st = interact(idStr, hdr, false);
    if (st.clicked) {
        openMenuId_ = isOpen ? 0 : mid;
        isOpen = (openMenuId_ == mid);
        menuOpenedThisFrame_ = isOpen;
        emitSound(UiSoundEvent::Click);
    } else if (openMenuId_ != 0 && !isOpen && st.hovered) {
        openMenuId_ = mid;
        isOpen = true;
        menuOpenedThisFrame_ = true;
    }

    if (isOpen || st.hovered) {
        canvas_->roundedRect(hdr.x, hdr.y, hdr.w, hdr.h,
                             isOpen ? theme_.controlActive : theme_.controlHover, 0.95f, 4.f);
    }
    canvas_->textAligned(hdr.x, hdr.y, hdr.w, hdr.h, std::string(label), sc,
                         isOpen ? theme_.accent : theme_.text, TextAlign::Center,
                         TextAlign::Center, 1.f, theme_.font);

    if (!isOpen)
        return false;

    wantsEscape_ = true;
    activeMenuPopupRect_ = {hdr.x, menuBarH_ + 1.f, 224.f, 8.f};
    activeMenuItemY_ = activeMenuPopupRect_.y + 4.f;
    canvas_->pushLayer(kPopupLayer);
    ++activePopupDepth_;
    pushId(idStr);
    // Reserve background slot in active layer; endMenu() updates final height.
    canvas_->roundedRect(activeMenuPopupRect_.x, activeMenuPopupRect_.y, activeMenuPopupRect_.w,
                         24.f, theme_.panelBg, 0.98f, theme_.cornerRadius, 1.1f, theme_.accent,
                         0.60f);
    return true;
}

bool UiContext::menuItem(std::string_view label, std::string_view shortcut, bool enabled,
                         bool checked) {
    if (!canvas_ || activePopupDepth_ == 0)
        return false;
    const float itemH = 26.f;
    UiRect ir{activeMenuPopupRect_.x + 4.f, activeMenuItemY_, activeMenuPopupRect_.w - 8.f, itemH};
    activeMenuItemY_ += itemH;
    activeMenuPopupRect_.h = (activeMenuItemY_ - activeMenuPopupRect_.y) + 4.f;

    bool clicked = false;
    bool hovered = false;
    if (enabled) {
        auto st = interact(label, ir, false);
        hovered = st.hovered;
        if (st.clicked) {
            clicked = true;
            openMenuId_ = 0;
            emitSound(UiSoundEvent::Click);
        }
    }
    if (hovered)
        canvas_->roundedRect(ir.x, ir.y, ir.w, ir.h, theme_.controlHover, 0.95f, 4.f);
    if (checked)
        canvas_->icon(ir.x + 6.f, ir.y + (ir.h - 9.f) * 0.5f, UiIcon::Check, 1.25f, theme_.accent,
                      1.f);

    const float sc = activeTextScale(1.25f);
    Vec3 fg = enabled ? (hovered ? theme_.accent : theme_.text) : theme_.muted;
    float alpha = enabled ? 1.f : 0.55f;
    canvas_->textAligned(ir.x + 22.f, ir.y, ir.w - 86.f, ir.h, std::string(label),
                         fitScale(label, sc, ir.w - 86.f), fg, TextAlign::Start, TextAlign::Center,
                         alpha, theme_.font);
    if (!shortcut.empty()) {
        canvas_->textAligned(ir.x + ir.w - 78.f, ir.y, 70.f, ir.h, std::string(shortcut),
                             fitScale(shortcut, activeTextScale(1.1f), 70.f), theme_.muted,
                             TextAlign::End, TextAlign::Center, alpha * 0.85f, theme_.font);
    }
    return clicked;
}

void UiContext::endMenu() {
    if (!canvas_ || activePopupDepth_ == 0)
        return;
    // Patch the popup background item's height now that all menuItems have been emitted.
    auto &layerItems = canvas_->overlayLayers[kPopupLayer];
    for (auto it = layerItems.rbegin(); it != layerItems.rend(); ++it) {
        if (it->kind == HudItemKind::RoundedRect &&
            std::abs(it->x - activeMenuPopupRect_.x) < 0.5f &&
            std::abs(it->y - activeMenuPopupRect_.y) < 0.5f &&
            std::abs(it->w - activeMenuPopupRect_.w) < 0.5f) {
            it->h = activeMenuPopupRect_.h;
            break;
        }
    }
    registerHitRect(activeMenuPopupRect_);
    popId();
    --activePopupDepth_;
    canvas_->popLayer();
}

UiTreeNodeResult UiContext::treeNode(std::string_view idStr, std::string_view label, int depth,
                                     bool hasChildren, bool &expanded, bool selected) {
    UiTreeNodeResult res{};
    if (!canvas_)
        return res;
    const float rowH = effectiveRowHeight(24.f);
    UiRect r = nextRect(rowH);
    res.rect = r;
    lastItemRect_ = r;
    const float indent = float(std::max(0, depth)) * 14.f;
    UiRect chevRect{r.x + indent + 2.f, r.y + 2.f, 18.f, r.h - 4.f};

    bool toggledChevron = false;
    if (hasChildren) {
        pushId(idStr);
        auto cst = interact("chev", chevRect, false);
        popId();
        if (cst.clicked) {
            expanded = !expanded;
            toggledChevron = true;
            emitSound(UiSoundEvent::Toggle);
        }
    }

    auto st = interact(idStr, r, true);
    if (st.clicked && !toggledChevron) {
        res.clicked = true;
        if (in_.mouseDoubleClick)
            res.doubleClicked = true;
    }
    if (st.rightClicked)
        res.rightClicked = true;

    if (selected || st.hovered) {
        canvas_->roundedRect(r.x, r.y + 1.f, r.w, r.h - 2.f,
                             selected ? theme_.accentDark : theme_.controlHover,
                             selected ? 0.65f : 0.72f, 4.f, selected ? 1.f : 0.f, theme_.accent,
                             selected ? 0.75f : 0.f);
    }
    if (hasChildren) {
        canvas_->icon(chevRect.x + 4.f, chevRect.y + (chevRect.h - 9.f) * 0.5f,
                      expanded ? UiIcon::ChevronDown : UiIcon::ChevronRight, 1.2f,
                      selected ? theme_.text : theme_.muted, 0.95f);
    }
    const float textX = r.x + indent + 22.f;
    const float textW = std::max(12.f, r.x + r.w - textX - 6.f);
    const float sc = activeTextScale(1.25f);
    canvas_->pushClip(textX, r.y, textW, r.h);
    canvas_->textAligned(textX, r.y, textW, r.h, std::string(label), fitScale(label, sc, textW),
                         selected ? theme_.text : theme_.text, TextAlign::Start, TextAlign::Center,
                         1.f, theme_.font);
    canvas_->popClip();

    res.open = hasChildren && expanded;
    return res;
}

bool UiContext::dragFloatAt(std::string_view idStr, UiRect r, float &value, float speed,
                            float minVal, float maxVal, const char *fmt, Vec3 chipColor,
                            bool hasChip, std::string_view chipText) {
    if (!canvas_)
        return false;
    lastEditStarted_ = false;
    lastEditFinished_ = false;
    const UiId id = makeId(idStr);
    const float chipW = hasChip ? 16.f : 0.f;
    const UiRect fieldR{r.x + chipW, r.y, std::max(16.f, r.w - chipW), r.h};

    if (hasChip) {
        canvas_->roundedRect(r.x, r.y, chipW + 2.f, r.h, chipColor, 0.92f, 3.f);
        if (!chipText.empty()) {
            canvas_->textAligned(r.x, r.y, chipW, r.h, std::string(chipText),
                                 activeTextScale(1.1f), {0.98, 0.98, 0.98}, TextAlign::Center,
                                 TextAlign::Center, 1.f, theme_.font);
        }
    }

    bool changed = false;
    if (dragFloatEditId_ == id) {
        // Inline numeric text editing mode.
        if (in_.mousePressed && !fieldR.contains(in_.mouseX, in_.mouseY)) {
            char *endPtr = nullptr;
            float parsed = std::strtof(dragFloatBuf_.c_str(), &endPtr);
            if (endPtr && endPtr != dragFloatBuf_.c_str() && std::isfinite(parsed)) {
                float clamped = std::clamp(parsed, minVal, maxVal);
                if (clamped != value) {
                    value = clamped;
                    changed = true;
                }
            }
            dragFloatEditId_ = 0;
            focusedTextId_ = 0;
            lastEditFinished_ = true;
        } else {
            wantKeyboard_ = true;
            wantsEscape_ = true;
            for (char c : in_.textEntered) {
                if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+') {
                    if (textSelectAll_) {
                        dragFloatBuf_.clear();
                        textSelectAll_ = false;
                    }
                    if (dragFloatBuf_.size() < 24)
                        dragFloatBuf_.push_back(c);
                }
            }
            if (in_.keyBackspace && !dragFloatBuf_.empty()) {
                if (textSelectAll_) {
                    dragFloatBuf_.clear();
                    textSelectAll_ = false;
                } else {
                    dragFloatBuf_.pop_back();
                }
            }
            if (in_.keyEscape) {
                value = dragFloatOrig_;
                dragFloatEditId_ = 0;
                focusedTextId_ = 0;
                textSelectAll_ = false;
            } else if (in_.keyEnter) {
                char *endPtr = nullptr;
                float parsed = std::strtof(dragFloatBuf_.c_str(), &endPtr);
                if (endPtr && endPtr != dragFloatBuf_.c_str() && std::isfinite(parsed)) {
                    float clamped = std::clamp(parsed, minVal, maxVal);
                    if (clamped != value) {
                        value = clamped;
                        changed = true;
                    }
                }
                dragFloatEditId_ = 0;
                focusedTextId_ = 0;
                textSelectAll_ = false;
                lastEditFinished_ = true;
            }
        }
        canvas_->roundedRect(fieldR.x, fieldR.y, fieldR.w, fieldR.h, theme_.controlActive, 0.98f,
                             3.f, 1.3f, theme_.accent, 0.95f);
        const float sc = activeTextScale(1.2f);
        canvas_->pushClip(fieldR.x + 4.f, fieldR.y, std::max(4.f, fieldR.w - 8.f), fieldR.h);
        canvas_->textAligned(fieldR.x + 5.f, fieldR.y, std::max(4.f, fieldR.w - 10.f), fieldR.h,
                             dragFloatBuf_, sc, theme_.text, TextAlign::Start, TextAlign::Center,
                             1.f, theme_.font);
        canvas_->popClip();
        return changed;
    }

    auto st = interact(idStr, fieldR, true);
    if (st.pressed) {
        dragFloatOrig_ = value;
        dragAccumDist_ = 0.f;
        lastEditStarted_ = true;
    }
    if (st.held && std::abs(st.dragDeltaX) > 0.f) {
        dragAccumDist_ += std::abs(st.dragDeltaX);
        if (dragAccumDist_ > 2.5f) {
            float mult = in_.modShift ? 0.1f : 1.f;
            float nextVal = std::clamp(value + st.dragDeltaX * speed * mult, minVal, maxVal);
            if (nextVal != value) {
                value = nextVal;
                changed = true;
            }
        }
    }
    if (st.released) {
        if (dragAccumDist_ <= 2.5f && st.hovered) {
            // Click without drag -> enter inline numeric typing.
            dragFloatEditId_ = id;
            focusedTextId_ = id;
            dragFloatBuf_ = formatSliderValue(value, fmt, "%.3f");
            textSelectAll_ = true;
            wantKeyboard_ = true;
            wantsEscape_ = true;
        } else {
            lastEditFinished_ = true;
        }
    }

    const std::string valStr = formatSliderValue(value, fmt, "%.3f");
    canvas_->roundedRect(fieldR.x, fieldR.y, fieldR.w, fieldR.h,
                         st.held ? theme_.controlActive
                                 : (st.hovered ? theme_.controlHover : theme_.controlBg),
                         0.94f, 3.f, 1.f,
                         (st.hovered || st.held) ? theme_.accent : theme_.border,
                         (st.hovered || st.held) ? 0.80f : theme_.borderAlpha);
    const float sc = activeTextScale(1.2f);
    canvas_->pushClip(fieldR.x + 3.f, fieldR.y, std::max(4.f, fieldR.w - 6.f), fieldR.h);
    canvas_->textAligned(fieldR.x + 4.f, fieldR.y, std::max(4.f, fieldR.w - 8.f), fieldR.h,
                         valStr, fitScale(valStr, sc, fieldR.w - 8.f), theme_.text,
                         TextAlign::Center, TextAlign::Center, 1.f, theme_.font);
    canvas_->popClip();
    return changed;
}

bool UiContext::dragFloat(std::string_view idStr, std::string_view label, float &value, float speed,
                          float minVal, float maxVal, const char *fmt) {
    if (!canvas_)
        return false;
    UiRect r = nextRect(effectiveRowHeight(24.f));
    const float ctrlW = label.empty() ? r.w : std::min(150.f, r.w * 0.52f);
    if (!label.empty()) {
        const float lw = std::max(12.f, r.w - ctrlW - 6.f);
        canvas_->textAligned(r.x, r.y, lw, r.h, std::string(label),
                             fitScale(label, activeTextScale(1.25f), lw), theme_.text,
                             TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }
    return dragFloatAt(idStr, {r.x + r.w - ctrlW, r.y + 1.f, ctrlW, r.h - 2.f}, value, speed,
                       minVal, maxVal, fmt);
}

bool UiContext::vec3Field(std::string_view idStr, std::string_view label, Vec3 &value, float speed,
                          float resetValue) {
    if (!canvas_)
        return false;
    bool changed = false;
    bool anyStarted = false;
    bool anyFinished = false;
    if (!label.empty()) {
        UiRect lr = nextRect(18.f);
        canvas_->textAligned(lr.x, lr.y, lr.w, lr.h, std::string(label),
                             fitScale(label, activeTextScale(1.2f), lr.w), theme_.muted,
                             TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }
    UiRect row = nextRect(effectiveRowHeight(24.f));
    const float gap = 4.f;
    const float cellW = std::max(24.f, (row.w - gap * 2.f) / 3.f);
    const Vec3 chips[3] = {{.82, .24, .24}, {.22, .68, .36}, {.24, .48, .86}};
    const char *names[3] = {"X", "Y", "Z"};
    float *comps[3] = {&value.x, &value.y, &value.z};

    pushId(idStr);
    for (int i = 0; i < 3; ++i) {
        UiRect cr{row.x + float(i) * (cellW + gap), row.y + 1.f, cellW, row.h - 2.f};
        float f = *comps[i];
        if (dragFloatAt(names[i], cr, f, speed, -1e9f, 1e9f, "%.2f", chips[i], true, names[i])) {
            *comps[i] = f;
            changed = true;
        }
        anyStarted |= lastEditStarted_;
        anyFinished |= lastEditFinished_;
        // Right-click on the axis chip resets that component.
        UiRect chipRect{cr.x, cr.y, 16.f, cr.h};
        if (in_.mouseRightPressed && pointerAllowed(chipRect)) {
            if (*comps[i] != resetValue) {
                *comps[i] = resetValue;
                changed = true;
                anyStarted = true;
                anyFinished = true;
            }
        }
    }
    popId();
    lastEditStarted_ = anyStarted;
    lastEditFinished_ = anyFinished;
    return changed;
}

bool UiContext::colorPicker(std::string_view idStr, std::string_view label, Vec3 &rgb) {
    if (!canvas_)
        return false;
    lastEditStarted_ = false;
    lastEditFinished_ = false;
    UiRect r = nextRect(effectiveRowHeight(24.f));
    const float swatchW = std::min(120.f, r.w * 0.45f);
    UiRect sw{r.x + r.w - swatchW, r.y + 2.f, swatchW, r.h - 4.f};
    if (!label.empty()) {
        const float lw = std::max(12.f, r.w - swatchW - 6.f);
        canvas_->textAligned(r.x, r.y, lw, r.h, std::string(label),
                             fitScale(label, activeTextScale(1.25f), lw), theme_.text,
                             TextAlign::Start, TextAlign::Center, 1.f, theme_.font);
    }

    UiId pid = makeId(idStr);
    bool isOpen = (openColorPickerId_ == pid);
    auto st = interact(idStr, sw, true);
    if (st.clicked) {
        if (isOpen) {
            openColorPickerId_ = 0;
            lastEditFinished_ = true;
        } else {
            openColorPickerId_ = pid;
            colorPickerOrig_ = rgb;
            lastEditStarted_ = true;
        }
        isOpen = (openColorPickerId_ == pid);
        emitSound(UiSoundEvent::Click);
    }

    Vec3 c{std::clamp(rgb.x, 0.0f, 1.0f), std::clamp(rgb.y, 0.0f, 1.0f),
           std::clamp(rgb.z, 0.0f, 1.0f)};
    canvas_->roundedRect(sw.x, sw.y, sw.w, sw.h, c, 1.f, 4.f, 1.2f,
                         (st.hovered || isOpen) ? theme_.accent : theme_.border,
                         (st.hovered || isOpen) ? 0.9f : 0.45f);
    char hex[16]{};
    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", int(std::lround(c.x * 255.0)),
                  int(std::lround(c.y * 255.0)), int(std::lround(c.z * 255.0)));
    double lum = 0.299 * c.x + 0.587 * c.y + 0.114 * c.z;
    Vec3 txtCol = lum > 0.55 ? Vec3{0.08, 0.09, 0.10} : Vec3{0.96, 0.97, 0.98};
    canvas_->textAligned(sw.x, sw.y, sw.w, sw.h, hex, activeTextScale(1.1f), txtCol,
                         TextAlign::Center, TextAlign::Center, 1.f, theme_.font);

    bool changed = false;
    if (openColorPickerId_ == pid) {
        wantsEscape_ = true;
        const float popW = 220.f, popH = 136.f;
        float px = std::clamp(sw.x + sw.w - popW, 8.f, std::max(8.f, in_.windowWidth - popW - 8.f));
        float py = sw.y + sw.h + 4.f;
        if (py + popH > in_.windowHeight - 8.f)
            py = std::max(8.f, sw.y - popH - 4.f);
        UiRect pop{px, py, popW, popH};

        if (!hostBlocked_ &&
            (in_.keyEscape ||
             (in_.mousePressed && !pop.contains(in_.mouseX, in_.mouseY) &&
              !sw.contains(in_.mouseX, in_.mouseY)))) {
            openColorPickerId_ = 0;
            lastEditFinished_ = true;
            return false;
        }

        canvas_->pushLayer(kPopupLayer);
        ++activePopupDepth_;
        registerHitRect(pop);
        canvas_->shadowRect(pop.x, pop.y, pop.w, pop.h, 6.f, 10.f, 0.42f);
        canvas_->roundedRect(pop.x, pop.y, pop.w, pop.h, theme_.panelBg, 0.98f,
                             theme_.cornerRadius, 1.2f, theme_.accent, 0.72f);
        canvas_->roundedRect(pop.x + 10.f, pop.y + 10.f, pop.w - 20.f, 22.f, c, 1.f, 4.f, 1.f,
                             theme_.border, 0.3f);

        pushId(idStr);
        bool pickerStarted = lastEditStarted_;
        bool pickerFinished = lastEditFinished_;
        float cr = float(rgb.x), cg = float(rgb.y), cb = float(rgb.z);
        if (sliderAt("R", {pop.x + 10.f, pop.y + 40.f, pop.w - 20.f, 24.f}, "R", cr, 0.f, 1.f,
                     "%.2f")) {
            rgb.x = double(cr);
            changed = true;
        }
        pickerStarted |= lastEditStarted_;
        pickerFinished |= lastEditFinished_;
        if (sliderAt("G", {pop.x + 10.f, pop.y + 70.f, pop.w - 20.f, 24.f}, "G", cg, 0.f, 1.f,
                     "%.2f")) {
            rgb.y = double(cg);
            changed = true;
        }
        pickerStarted |= lastEditStarted_;
        pickerFinished |= lastEditFinished_;
        if (sliderAt("B", {pop.x + 10.f, pop.y + 100.f, pop.w - 20.f, 24.f}, "B", cb, 0.f, 1.f,
                     "%.2f")) {
            rgb.z = double(cb);
            changed = true;
        }
        pickerStarted |= lastEditStarted_;
        pickerFinished |= lastEditFinished_;
        lastEditStarted_ = pickerStarted;
        lastEditFinished_ = pickerFinished;
        popId();
        --activePopupDepth_;
        canvas_->popLayer();
    }
    return changed;
}

void UiContext::beginDragSource(std::string_view idStr, const UiRect &itemRect,
                                UiDragPayload payload) {
    if (!canvas_ || hostBlocked_ || modalActiveThisFrame_)
        return;
    lastItemRect_ = itemRect;
    UiId id = makeId(idStr);
    if (in_.mousePressed && pointerAllowed(itemRect)) {
        dragCandidateId_ = id;
        dragOriginX_ = in_.mouseX;
        dragOriginY_ = in_.mouseY;
        dragCandidatePayload_ = std::move(payload);
    }
}

bool UiContext::hasActiveDrag(std::string_view acceptedType) const {
    if (!dragActive_ || dragConsumedThisFrame_)
        return false;
    if (acceptedType.empty())
        return true;
    return activeDragPayload_.type == acceptedType;
}

std::optional<UiDragPayload> UiContext::acceptDragDrop(const UiRect &targetRect,
                                                       std::string_view acceptedType,
                                                       bool drawHighlight) {
    if (!canvas_ || !hasActiveDrag(acceptedType))
        return std::nullopt;
    if (!targetRect.contains(in_.mouseX, in_.mouseY))
        return std::nullopt;
    if (drawHighlight) {
        canvas_->pushLayer(120);
        canvas_->roundedRect(targetRect.x, targetRect.y, targetRect.w, targetRect.h, theme_.accent,
                             0.14f, 4.f, 2.f, theme_.accent, 0.92f);
        canvas_->popLayer();
    }
    if (in_.mouseReleased) {
        dragConsumedThisFrame_ = true;
        dragActive_ = false;
        dragCandidateId_ = 0;
        return activeDragPayload_;
    }
    return std::nullopt;
}

void UiToastQueue::push(std::string message, float durationSec, Vec3 accent) {
    if (message.empty())
        return;
    const float dur = std::max(0.5f, durationSec);
    toasts_.push_back({std::move(message), accent, dur, dur});
    if (toasts_.size() > 6)
        toasts_.erase(toasts_.begin());
}

void UiToastQueue::update(float dt) {
    if (dt <= 0.f)
        return;
    for (auto &t : toasts_)
        t.remaining -= dt;
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(),
                                 [](const Toast &t) { return t.remaining <= 0.f; }),
                  toasts_.end());
}

void UiToastQueue::draw(UiContext &ui, UiAnchor anchor, float offsetX, float offsetY) {
    if (toasts_.empty())
        return;
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    const float sc = (th.font && th.font->valid()) ? th.fontScale : 1.25f;
    const float itemH = std::max(30.f, HudCanvas::measureTextHeight(sc, th.font) + 14.f);
    const float gap = 8.f;
    const bool growUp = (anchor == UiAnchor::BottomLeft || anchor == UiAnchor::BottomCenter ||
                         anchor == UiAnchor::BottomRight);

    c.pushLayer(kToastLayer);
    for (std::size_t i = 0; i < toasts_.size(); ++i) {
        const auto &t = toasts_[i];
        const float fade = std::clamp(t.remaining / 0.35f, 0.f, 1.f);
        const float w =
            std::clamp(HudCanvas::measureTextWidth(t.message, sc, th.font) + 32.f, 160.f, 420.f);
        const float shiftY = float(i) * (itemH + gap);
        UiRect r = ui.anchoredRect(anchor, w, itemH, offsetX,
                                   growUp ? (offsetY + shiftY) : (offsetY + shiftY));
        c.shadowRect(r.x, r.y, r.w, r.h, 6.f, 10.f, 0.35f * fade);
        c.roundedRect(r.x, r.y, r.w, r.h, th.panelBg, 0.94f * fade, 6.f, 1.1f, t.accent,
                      0.75f * fade);
        c.rect(r.x + 1.f, r.y + 4.f, 3.f, r.h - 8.f, t.accent, fade);
        c.textAligned(r.x + 14.f, r.y, r.w - 22.f, r.h, t.message, sc, th.text, TextAlign::Start,
                      TextAlign::Center, fade, th.font);
    }
    c.popLayer();
}

} // namespace sos
