#include "ui/UiInternal.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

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
    UiId h = idStack_.empty() ? ui_detail::kFnvOffset : idStack_.back();
    h ^= 0x9e3779b97f4a7c15ull;
    return ui_detail::fnvMix(h, label);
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
    if (activeModalDepth_ == 0 && activePopupDepth_ == 0) {
        if (modalActivePrevFrame_ || modalActiveThisFrame_)
            return false;
        for (const auto &br : currentOverlayBlockRects_) {
            if (br.contains(in_.mouseX, in_.mouseY))
                return false;
        }
        if (popupActivePrevFrame_ || openMenuId_ != 0 || openDropdownId_ != 0 ||
            openColorPickerId_ != 0) {
            for (const auto &br : prevOverlayBlockRects_) {
                if (br.contains(in_.mouseX, in_.mouseY))
                    return false;
            }
        }
    }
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
    const float clampedDt = std::clamp(in_.dt, 0.f, 0.25f);
    elapsedTime_ += clampedDt;
    caretBlink_ += clampedDt;
    if (caretBlink_ > 1.0f)
        caretBlink_ -= 1.0f;

    focusedTextSeenThisFrame_ = false;
    dragFloatEditSeenThisFrame_ = false;
    if (in_.mouseReleased || !in_.mouseDown)
        doubleClickPendingId_ = 0;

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
    popupActivePrevFrame_ = popupActiveThisFrame_;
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
    currentOverlayBlockRects_.clear();
    pendingTooltip_.clear();

    if (!hasPrevMouse_) {
        prevMouseX_ = in_.mouseX;
        prevMouseY_ = in_.mouseY;
        hasPrevMouse_ = true;
    }
}

void UiContext::endFrame() {
    if (focusedTextId_ != 0 && !focusedTextSeenThisFrame_) {
        focusedTextId_ = 0;
        textSelectAll_ = false;
    }
    if (dragFloatEditId_ != 0 && !dragFloatEditSeenThisFrame_) {
        dragFloatEditId_ = 0;
        dragFloatBuf_.clear();
        textSelectAll_ = false;
    }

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
        canvas_->pushLayer(ui_detail::kTooltipLayer);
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
    prevOverlayBlockRects_ = currentOverlayBlockRects_;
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
    UiId base = idStack_.empty() ? ui_detail::kFnvOffset : idStack_.back();
    idStack_.push_back(ui_detail::fnvMix(base ^ 0x517cc1b727220a95ull, id));
}

void UiContext::pushId(int id) {
    UiId base = idStack_.empty() ? ui_detail::kFnvOffset : idStack_.back();
    idStack_.push_back((base ^ static_cast<UiId>(id + 1)) * ui_detail::kFnvPrime);
}

void UiContext::popId() {
    if (!idStack_.empty())
        idStack_.pop_back();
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

    c.pushLayer(ui_detail::kToastLayer);
    for (std::size_t i = 0; i < toasts_.size(); ++i) {
        const auto &t = toasts_[i];
        const float fade = std::clamp(t.remaining / 0.35f, 0.f, 1.f);
        const float w =
            std::clamp(HudCanvas::measureTextWidth(t.message, sc, th.font) + 32.f, 160.f, 420.f);
        const float shiftY = float(i) * (itemH + gap);
        UiRect r = ui.anchoredRect(anchor, w, itemH, offsetX, offsetY + shiftY);
        c.shadowRect(r.x, r.y, r.w, r.h, 6.f, 10.f, 0.35f * fade);
        c.roundedRect(r.x, r.y, r.w, r.h, th.panelBg, 0.94f * fade, 6.f, 1.1f, t.accent,
                      0.75f * fade);
        c.rect(r.x + 1.f, r.y + 4.f, 3.f, r.h - 8.f, t.accent, fade);
        c.textAligned(r.x + 14.f, r.y, r.w - 22.f, r.h, t.message, sc, th.text, TextAlign::Start,
                      TextAlign::Center, fade, th.font);
    }
    (void)growUp;
    c.popLayer();
}

} // namespace sos
