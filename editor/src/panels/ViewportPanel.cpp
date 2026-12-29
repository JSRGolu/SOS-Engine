#include "PanelCommon.hpp"
#include <algorithm>
#include <array>

namespace sos::editor {

void EditorPanels::drawViewportChrome(UiContext &ui, EditorState &state, UiRect vp,
                                      EditorPanelActions &act) {
    // Accept asset drag-and-drop onto the 3D Scene Viewport!
    if (state.mode == EditorMode::Edit) {
        const char *vpTypes[] = {"asset:model", "asset:prefab", "asset:material", "asset:audio"};
        for (const char *t : vpTypes) {
            if (auto dropped = ui.acceptDragDrop(vp, t, true)) {
                act.viewportDrop = std::move(*dropped);
                act.viewportDropX = ui.input().mouseX - vp.x;
                act.viewportDropY = ui.input().mouseY - vp.y;
                break;
            }
        }
    }

    auto &c = ui.canvas();
    const auto &th = ui.theme();
    const bool playing = state.mode != EditorMode::Edit;
    const bool paused = state.mode == EditorMode::Paused;

    if (playing) {
        Vec3 borderCol = paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56};
        c.roundedRect(vp.x + 1.f, vp.y + 1.f, std::max(0.f, vp.w - 2.f), std::max(0.f, vp.h - 2.f),
                      {0, 0, 0}, 0.f, 0.f, 3.f, borderCol, 0.92f);
    }

    std::string chip;
    if (state.mode == EditorMode::Edit) {
        chip = "SCENE VIEW  |  RMB+WASD Fly  Alt+LMB Orbit  MMB Pan  F Focus  |  Drop Assets Here";
    } else if (paused) {
        chip = "PLAY MODE (PAUSED)  |  Inspect Live Scene  |  F5 Stop";
    } else {
        chip = "PLAY MODE  |  Esc Release Cursor  |  F5 Stop";
    }
    const float ts = panel_detail::uiTextScale(th, 1.15f);
    const float chipW =
        std::min(vp.w - 260.f, HudCanvas::measureTextWidth(chip, ts, th.font) + 22.f);
    c.roundedRect(vp.x + 10.f, vp.y + 10.f, chipW, 24.f, th.panelBg, 0.78f, 4.f, 1.f,
                  playing ? (paused ? Vec3{0.96, 0.72, 0.22} : Vec3{0.22, 0.86, 0.56}) : th.border,
                  playing ? 0.85f : 0.28f);
    c.textAligned(vp.x + 18.f, vp.y + 10.f, chipW - 16.f, 24.f, chip, ts, th.text,
                  TextAlign::Start, TextAlign::Center, 0.95f, th.font);

    // Blender-style 4-mode Viewport Shading switcher (top-right of 3D viewport)
    if (vp.w > 340.f) {
        static constexpr std::array<std::pair<const char *, ViewportShadingMode>, 4> kModes{{
            {"Wire", ViewportShadingMode::Wireframe},
            {"Solid", ViewportShadingMode::Solid},
            {"LookDev", ViewportShadingMode::MaterialPreview},
            {"Render", ViewportShadingMode::Rendered},
        }};
        float bx = vp.x + vp.w - 10.f - 4.f * 58.f - 3.f * 4.f;
        float by = vp.y + 10.f;
        for (int i = 0; i < 4; ++i) {
            bool active = (state.shadingMode == kModes[i].second);
            std::string bid = "vp_shade_" + std::to_string(i);
            if (ui.buttonAt(bid, {bx, by, 58.f, 24.f}, kModes[i].first, active)) {
                state.shadingMode = kModes[i].second;
                state.wireframe = (state.shadingMode == ViewportShadingMode::Wireframe);
            }
            bx += 62.f;
        }
    }
}

} // namespace sos::editor
