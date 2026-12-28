#include "UiInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace sos {
namespace {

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

} // namespace

namespace ui_detail {

std::string formatSliderValue(float value, const char *fmt, const char *fallbackFmt) {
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

} // namespace ui_detail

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

    if (isFocused)
        focusedTextSeenThisFrame_ = true;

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
        dragFloatEditSeenThisFrame_ = true;
        if (focusedTextId_ == id)
            focusedTextSeenThisFrame_ = true;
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
            dragFloatEditSeenThisFrame_ = true;
            focusedTextId_ = id;
            focusedTextSeenThisFrame_ = true;
            dragFloatBuf_ = ui_detail::formatSliderValue(value, fmt, "%.3f");
            textSelectAll_ = true;
            wantKeyboard_ = true;
            wantsEscape_ = true;
        } else {
            lastEditFinished_ = true;
        }
    }

    const std::string valStr = ui_detail::formatSliderValue(value, fmt, "%.3f");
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
        popupActiveThisFrame_ = true;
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

        currentOverlayBlockRects_.push_back(pop);
        canvas_->pushLayer(ui_detail::kPopupLayer);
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

} // namespace sos
