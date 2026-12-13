#include "game/HudCanvas.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

void HudCanvas::pushLayer(int zOrder) { layerStack_.push_back(zOrder); }

void HudCanvas::popLayer() {
    if (!layerStack_.empty())
        layerStack_.pop_back();
}

float HudCanvas::measureTextWidth(std::string_view value, float scale, const FontAssetPtr &font) {
    if (value.empty() || scale <= 0.f)
        return 0.f;
    if (font && font->valid())
        return font->measureWidth(value, scale);
    return float(value.size()) * 6.f * scale - scale;
}

float HudCanvas::measureTextHeight(float scale, const FontAssetPtr &font) {
    if (scale <= 0.f)
        return 0.f;
    if (font && font->valid())
        return font->measureHeight(scale);
    return 7.f * scale;
}

std::vector<std::string> HudCanvas::wrapText(std::string_view value, float maxWidth, float scale,
                                             const FontAssetPtr &font) {
    std::vector<std::string> lines;
    if (value.empty())
        return lines;
    if (maxWidth <= 0.f) {
        lines.emplace_back(value);
        return lines;
    }

    std::size_t pos = 0;
    while (pos <= value.size()) {
        std::size_t nl = value.find('\n', pos);
        std::string_view para =
            (nl == std::string_view::npos) ? value.substr(pos) : value.substr(pos, nl - pos);
        if (para.empty()) {
            lines.emplace_back();
        } else {
            std::string cur;
            std::size_t i = 0;
            while (i < para.size()) {
                while (i < para.size() && para[i] == ' ')
                    ++i;
                if (i >= para.size())
                    break;
                std::size_t j = i;
                while (j < para.size() && para[j] != ' ')
                    ++j;
                std::string_view word = para.substr(i, j - i);
                std::string candidate = cur.empty() ? std::string(word) : (cur + " " + std::string(word));
                if (measureTextWidth(candidate, scale, font) <= maxWidth) {
                    cur = std::move(candidate);
                } else {
                    if (!cur.empty()) {
                        lines.push_back(std::move(cur));
                        cur.clear();
                    }
                    if (measureTextWidth(word, scale, font) <= maxWidth) {
                        cur = std::string(word);
                    } else {
                        // Break single word longer than maxWidth by character.
                        for (char ch : word) {
                            std::string next = cur + ch;
                            if (!cur.empty() && measureTextWidth(next, scale, font) > maxWidth) {
                                lines.push_back(std::move(cur));
                                cur.clear();
                            }
                            cur.push_back(ch);
                        }
                    }
                }
                i = j;
            }
            if (!cur.empty())
                lines.push_back(std::move(cur));
        }
        if (nl == std::string_view::npos)
            break;
        pos = nl + 1;
    }
    return lines;
}

void HudCanvas::text(float x, float y, std::string value, float scale, Vec3 color, float alpha,
                     FontAssetPtr font) {
    Item it;
    it.kind = HudItemKind::Text;
    it.x = x;
    it.y = y;
    it.scale = scale;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    it.label = std::move(value);
    it.font = std::move(font);
    activeItems().push_back(std::move(it));
}

void HudCanvas::textAligned(float x, float y, float w, float h, std::string value, float scale,
                            Vec3 color, TextAlign hAlign, TextAlign vAlign, float alpha,
                            FontAssetPtr font) {
    float tw = measureTextWidth(value, scale, font);
    float th = measureTextHeight(scale, font);
    float tx = x;
    if (hAlign == TextAlign::Center)
        tx = x + (w - tw) * 0.5f;
    else if (hAlign == TextAlign::End)
        tx = x + w - tw;
    float ty = y;
    if (vAlign == TextAlign::Center)
        ty = y + (h - th) * 0.5f;
    else if (vAlign == TextAlign::End)
        ty = y + h - th;
    text(tx, ty, std::move(value), scale, color, alpha, std::move(font));
}

float HudCanvas::textWrapped(float x, float y, float maxWidth, std::string_view value, float scale,
                             Vec3 color, float alpha, FontAssetPtr font, float lineSpacing) {
    auto lines = wrapText(value, maxWidth, scale, font);
    if (lines.empty())
        return 0.f;
    const float lineH = measureTextHeight(scale, font);
    float curY = y;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (!lines[i].empty())
            text(x, curY, std::move(lines[i]), scale, color, alpha, font);
        curY += lineH + (i + 1 < lines.size() ? lineSpacing : 0.f);
    }
    return curY - y;
}

void HudCanvas::rect(float x, float y, float w, float h, Vec3 color, float alpha) {
    Item it;
    it.kind = HudItemKind::Rect;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::roundedRect(float x, float y, float w, float h, Vec3 color, float alpha,
                            float radius, float borderWidth, Vec3 borderColor, float borderAlpha) {
    Item it;
    it.kind = HudItemKind::RoundedRect;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    it.radius = std::max(0.f, radius);
    it.borderWidth = std::max(0.f, borderWidth);
    it.borderColor = borderColor;
    it.borderAlpha = std::clamp(borderAlpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::panel(float x, float y, float w, float h, std::string title, Vec3 bg, float alpha,
                      Vec3 accent, FontAssetPtr font, float fontScale) {
    roundedRect(x, y, w, h, bg, alpha, 8.f, 1.2f, {0.82, 0.88, 0.92}, 0.18f * alpha);
    if (!title.empty()) {
        const bool hasTtf = font && font->valid();
        const float preferredScale = hasTtf ? std::max(0.5f, fontScale) : 1.55f;
        const float minScale = hasTtf ? 0.5f : 0.95f;
        const float headerH = hasTtf ? std::max(31.f, measureTextHeight(preferredScale, font) + 12.f)
                                     : 31.f;
        roundedRect(x + 1.f, y + 1.f, std::max(0.f, w - 2.f), headerH,
                    {bg.x + 0.04, bg.y + 0.045, bg.z + 0.05}, std::min(1.f, alpha + 0.06f), 7.f);
        rect(x + 12.f, y + headerH + 1.f, std::max(0.f, w - 24.f), 1.5f, accent, 0.55f);
        float maxTitleW = std::max(16.f, w - 28.f);
        float titleScale = preferredScale;
        float tw = measureTextWidth(title, titleScale, font);
        if (tw > maxTitleW && tw > 0.f)
            titleScale = std::max(minScale, titleScale * (maxTitleW / tw));
        pushClip(x + 10.f, y + 2.f, std::max(0.f, w - 20.f), std::max(0.f, headerH - 2.f));
        textAligned(x + 14.f, y + 2.f, maxTitleW, std::max(0.f, headerH - 2.f), std::move(title),
                    titleScale, {.95, .96, .93}, TextAlign::Start, TextAlign::Center, 1.f,
                    std::move(font));
        popClip();
    }
}

void HudCanvas::bar(float x, float y, float w, float h, double f, Vec3 c, float alpha) {
    roundedRect(x, y, w, h, {.16, .20, .23}, alpha, std::min(4.f, h * 0.5f));
    float fillW = float(w * std::clamp(f, 0.0, 1.0));
    if (fillW > 0.5f)
        roundedRect(x, y, fillW, h, c, alpha, std::min(4.f, h * 0.5f));
}

void HudCanvas::crosshair(float x, float y, float alpha) {
    rect(x - 5.f, y - 1.f, 10.f, 2.f, {1, 1, 1}, alpha);
    rect(x - 1.f, y - 5.f, 2.f, 10.f, {1, 1, 1}, alpha);
}

void HudCanvas::icon(float x, float y, UiIcon id, float scale, Vec3 color, float alpha) {
    Item it;
    it.kind = HudItemKind::Icon;
    it.x = x;
    it.y = y;
    it.scale = scale;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    it.iconId = id;
    activeItems().push_back(std::move(it));
}

void HudCanvas::line(float x0, float y0, float x1, float y1, float thickness, Vec3 color,
                     float alpha) {
    Item it;
    it.kind = HudItemKind::Line;
    it.x = x0;
    it.y = y0;
    it.w = x1;
    it.h = y1;
    it.scale = std::max(0.5f, thickness);
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::image(float x, float y, float w, float h, TextureImagePtr texture, Vec3 tint,
                      float alpha, float radius, float u0, float v0, float u1, float v1) {
    if (!texture || !texture->valid() || w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    Item it;
    it.kind = HudItemKind::Image;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.color = tint;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    it.radius = std::max(0.f, radius);
    it.texture = std::move(texture);
    it.u0 = u0;
    it.v0 = v0;
    it.u1 = u1;
    it.v1 = v1;
    activeItems().push_back(std::move(it));
}

void HudCanvas::externalTexture(float x, float y, float w, float h, std::uint32_t slotId,
                                float radius, float u0, float v0, float u1, float v1) {
    if (slotId == 0 || w <= 0.f || h <= 0.f)
        return;
    Item it;
    it.kind = HudItemKind::ExternalTexture;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.color = {1, 1, 1};
    it.alpha = 1.f;
    it.radius = std::max(0.f, radius);
    it.externalSlot = slotId;
    it.u0 = u0;
    it.v0 = v0;
    it.u1 = u1;
    it.v1 = v1;
    activeItems().push_back(std::move(it));
}

void HudCanvas::nineSlice(float x, float y, float w, float h, TextureImagePtr texture, float leftPx,
                          float topPx, float rightPx, float bottomPx, Vec3 tint, float alpha) {
    if (!texture || !texture->valid() || w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    const float texW = float(texture->width);
    const float texH = float(texture->height);
    float l = std::clamp(leftPx, 0.f, texW * 0.49f);
    float r = std::clamp(rightPx, 0.f, texW * 0.49f);
    float t = std::clamp(topPx, 0.f, texH * 0.49f);
    float b = std::clamp(bottomPx, 0.f, texH * 0.49f);

    float dl = l, dr = r, dt = t, db = b;
    if (dl + dr > w && dl + dr > 0.f) {
        float s = w / (dl + dr);
        dl *= s;
        dr *= s;
    }
    if (dt + db > h && dt + db > 0.f) {
        float s = h / (dt + db);
        dt *= s;
        db *= s;
    }

    const float xs[4] = {x, x + dl, x + w - dr, x + w};
    const float ys[4] = {y, y + dt, y + h - db, y + h};
    const float us[4] = {0.f, l / texW, 1.f - r / texW, 1.f};
    const float vs[4] = {0.f, t / texH, 1.f - b / texH, 1.f};

    for (int row = 0; row < 3; ++row) {
        const float ch = ys[row + 1] - ys[row];
        if (ch <= 0.01f)
            continue;
        for (int col = 0; col < 3; ++col) {
            const float cw = xs[col + 1] - xs[col];
            if (cw <= 0.01f)
                continue;
            image(xs[col], ys[row], cw, ch, texture, tint, alpha, 0.f, us[col], vs[row],
                  us[col + 1], vs[row + 1]);
        }
    }
}

void HudCanvas::circle(float cx, float cy, float radius, Vec3 color, float alpha, float borderWidth,
                       Vec3 borderColor, float borderAlpha) {
    if (radius <= 0.f || (alpha <= 0.f && borderAlpha <= 0.f))
        return;
    Item it;
    it.kind = HudItemKind::Circle;
    it.x = cx - radius;
    it.y = cy - radius;
    it.w = radius * 2.f;
    it.h = radius * 2.f;
    it.radius = radius;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    it.borderWidth = std::max(0.f, borderWidth);
    it.borderColor = borderColor;
    it.borderAlpha = std::clamp(borderAlpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::radialArc(float cx, float cy, float outerRadius, float innerRadius,
                          float startAngleRad, float sweepAngleRad, Vec3 color, float alpha) {
    if (outerRadius <= 0.f || alpha <= 0.f || std::abs(sweepAngleRad) <= 1e-4f)
        return;
    Item it;
    it.kind = HudItemKind::RadialArc;
    it.x = cx;
    it.y = cy;
    it.w = outerRadius;
    it.h = std::clamp(innerRadius, 0.f, outerRadius);
    it.u0 = startAngleRad;
    it.u1 = sweepAngleRad;
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::gradientRect(float x, float y, float w, float h, Vec3 colorA, float alphaA,
                             Vec3 colorB, float alphaB, bool horizontal, float radius) {
    if (w <= 0.f || h <= 0.f || (alphaA <= 0.f && alphaB <= 0.f))
        return;
    Item it;
    it.kind = HudItemKind::GradientRect;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.color = colorA;
    it.alpha = std::clamp(alphaA, 0.f, 1.f);
    it.color2 = colorB;
    it.alpha2 = std::clamp(alphaB, 0.f, 1.f);
    it.horizontal = horizontal;
    it.radius = std::max(0.f, radius);
    activeItems().push_back(std::move(it));
}

void HudCanvas::shadowRect(float x, float y, float w, float h, float radius, float blur,
                           float alpha, Vec3 color) {
    if (w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    Item it;
    it.kind = HudItemKind::ShadowRect;
    it.x = x;
    it.y = y;
    it.w = w;
    it.h = h;
    it.radius = std::max(0.f, radius);
    it.u0 = std::max(1.f, blur);
    it.color = color;
    it.alpha = std::clamp(alpha, 0.f, 1.f);
    activeItems().push_back(std::move(it));
}

void HudCanvas::pushClip(float x, float y, float w, float h) {
    Item it;
    it.kind = HudItemKind::PushClip;
    it.x = x;
    it.y = y;
    it.w = std::max(0.f, w);
    it.h = std::max(0.f, h);
    activeItems().push_back(std::move(it));
}

void HudCanvas::popClip() {
    Item it;
    it.kind = HudItemKind::PopClip;
    activeItems().push_back(std::move(it));
}

} // namespace sos
