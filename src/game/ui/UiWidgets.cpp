#include "UiInternal.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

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
    UiRect r = nextRect(h, w, w);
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

    const std::string valStr = ui_detail::formatSliderValue(value, fmt, "%.2f");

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
        popupActiveThisFrame_ = true;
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

        currentOverlayBlockRects_.push_back(listRect);
        canvas_->pushLayer(ui_detail::kPopupLayer);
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
    popupActiveThisFrame_ = true;
    activeMenuPopupRect_ = {hdr.x, menuBarH_ + 1.f, 224.f, 8.f};
    activeMenuItemY_ = activeMenuPopupRect_.y + 4.f;
    canvas_->pushLayer(ui_detail::kPopupLayer);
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
    auto &layerItems = canvas_->overlayLayers[ui_detail::kPopupLayer];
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
    currentOverlayBlockRects_.push_back(activeMenuPopupRect_);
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

    const UiId nodeId = makeId(idStr);
    auto st = interact(idStr, r, true);
    if (st.pressed && !toggledChevron && in_.mouseDoubleClick)
        doubleClickPendingId_ = nodeId;
    if (st.clicked && !toggledChevron) {
        res.clicked = true;
        const bool withinTime = (elapsedTime_ - lastTreeClickTime_) <= 0.40f;
        const bool withinDist = std::abs(in_.mouseX - lastTreeClickX_) < 8.f &&
                                std::abs(in_.mouseY - lastTreeClickY_) < 8.f;
        if (in_.mouseDoubleClick || doubleClickPendingId_ == nodeId ||
            (lastTreeClickId_ == nodeId && withinTime && withinDist)) {
            res.doubleClicked = true;
            lastTreeClickId_ = 0;
            doubleClickPendingId_ = 0;
        } else {
            lastTreeClickId_ = nodeId;
            lastTreeClickTime_ = elapsedTime_;
            lastTreeClickX_ = in_.mouseX;
            lastTreeClickY_ = in_.mouseY;
        }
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

} // namespace sos
