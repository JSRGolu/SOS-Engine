#include "game/SettingsMenu.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace sos {
namespace {

constexpr std::array<std::string_view, 4> kTabLabels{"Graphics", "Post", "Audio", "Controls"};
constexpr std::array<std::string_view, 5> kScaleLabels{"Auto", "100%", "85%", "75%", "50%"};
constexpr std::array<std::string_view, 4> kAaLabels{"OFF", "MSAA 2X", "MSAA 4X", "FXAA"};
constexpr std::array<std::string_view, 4> kFrameCapLabels{"Uncapped", "60 FPS", "120 FPS", "144 FPS"};
constexpr std::array<unsigned, 4> kFrameCapValues{0u, 60u, 120u, 144u};
constexpr std::array<std::string_view, 2> kShadowResLabels{"1024", "2048"};
constexpr std::array<std::string_view, 2> kCascadeLabels{"1 Cascade", "2 Cascades"};
constexpr std::array<std::string_view, 3> kToneMapLabels{"None", "Neutral", "ACES"};
constexpr std::array<std::string_view, 5> kReverbLabels{"None", "Room", "Hall", "Cave", "Outdoor"};
constexpr std::array<std::string_view, 5> kBusLabels{"Master", "SFX", "Music", "Ambience", "UI"};

int scaleToIndex(const std::optional<float> &chosenScale) {
    if (!chosenScale)
        return 0;
    for (int i = 0; i < int(GraphicsSettings::scales.size()); ++i)
        if (std::abs(*chosenScale - GraphicsSettings::scales[size_t(i)]) < 0.01f)
            return i + 1;
    return 1;
}

int frameCapToIndex(unsigned cap) {
    for (int i = 0; i < int(kFrameCapValues.size()); ++i)
        if (kFrameCapValues[size_t(i)] == cap)
            return i;
    return 0;
}

} // namespace

bool SettingsMenu::applyCapturedBinding(InputMap &bindings, InputBinding captured) {
    if (listeningAction.empty())
        return false;
    bindings.rebind(listeningAction, listeningSlot, captured);
    listeningAction.clear();
    return true;
}

SettingsActions SettingsMenu::draw(UiContext &ui, GraphicsSettings &gfx,
                                   std::optional<float> &chosenScale, Antialiasing &chosenAa,
                                   bool &statsOverlay, SceneLighting &lighting,
                                   SettingsAudioState &audio, InputMap &bindings,
                                   bool gamepadConnected, std::string_view gamepadName) {
    SettingsActions act;
    if (!open)
        return act;

    float winW = ui.input().windowWidth;
    float winH = ui.input().windowHeight;
    float panelW = std::min(600.f, std::max(380.f, winW - 48.f));
    float panelH = std::min(580.f, std::max(400.f, winH - 48.f));
    float px = std::round((winW - panelW) * 0.5f);
    float py = std::round((winH - panelH) * 0.5f);

    // Subtle scrim behind the settings panel (world remains visible and live!).
    ui.canvas().rect(0, 0, winW, winH, {0.02, 0.03, 0.04}, 0.28f);
    ui.setKeyboardCaptured(true);

    int clampedTab = std::clamp(activeTab, 0, 3);
    if (ui.beginPanel("sos_settings_menu", px, py, panelW, panelH,
                      "SOS Settings  (Live Preview)", 56.f, &tabScroll[size_t(clampedTab)])) {
        ui.tabs("settings_tabs", activeTab, kTabLabels);
        ui.spacing(4.f);

        if (activeTab == 0) {
            // --- Graphics Tab ---
            int scaleIdx = scaleToIndex(chosenScale);
            if (ui.cycle("Render Scale", scaleIdx, kScaleLabels)) {
                if (scaleIdx == 0)
                    chosenScale.reset();
                else
                    chosenScale = GraphicsSettings::scales[size_t(scaleIdx - 1)];
                act.graphicsChanged = true;
            }
            if (ui.toggle("Dynamic Resolution", gfx.dynamicResolution))
                act.graphicsChanged = true;
            if (gfx.dynamicResolution) {
                if (ui.slider("Target GPU Budget", gfx.targetGpuMs, 6.f, 16.f, "%.1f ms", 0.5f))
                    act.graphicsChanged = true;
            }
            int aaIdx = int(chosenAa);
            if (ui.cycle("Anti-Aliasing", aaIdx, kAaLabels)) {
                chosenAa = Antialiasing(aaIdx);
                gfx.antialiasing = chosenAa;
                act.graphicsChanged = true;
            }
            if (ui.toggle("VSync", gfx.vsync))
                act.graphicsChanged = true;
            if (!gfx.vsync) {
                int capIdx = frameCapToIndex(gfx.frameCap);
                if (ui.cycle("Frame Cap", capIdx, kFrameCapLabels)) {
                    gfx.frameCap = kFrameCapValues[size_t(capIdx)];
                    act.graphicsChanged = true;
                }
            }
            if (ui.toggle("Depth Pre-Pass (Z-PrePass)", gfx.depthPrePass))
                act.graphicsChanged = true;
            ui.separator();
            ui.toggle("Sun Shadows", lighting.shadows);
            if (lighting.shadows) {
                int resIdx = lighting.shadowResolution >= 2048 ? 1 : 0;
                if (ui.cycle("Shadow Resolution", resIdx, kShadowResLabels))
                    lighting.shadowResolution = resIdx ? 2048u : 1024u;
                int casIdx = lighting.shadowCascades >= 2 ? 1 : 0;
                if (ui.cycle("Shadow Cascades", casIdx, kCascadeLabels))
                    lighting.shadowCascades = casIdx ? 2 : 1;
            }
            ui.toggle("Telemetry Overlay (F3)", statsOverlay);
        } else if (activeTab == 1) {
            // --- Post & Visuals Tab ---
            int tmIdx = int(lighting.post.toneMap);
            if (ui.cycle("Tone Mapping", tmIdx, kToneMapLabels))
                lighting.post.toneMap = ToneMap(tmIdx);
            ui.slider("Exposure", lighting.post.exposure, 0.40f, 2.20f, "%.2f", 0.05f);
            ui.toggle("HDR Bloom", lighting.post.bloom);
            if (lighting.post.bloom) {
                ui.slider("Bloom Threshold", lighting.post.bloomThreshold, 0.60f, 2.50f, "%.2f", 0.05f);
                ui.slider("Bloom Intensity", lighting.post.bloomIntensity, 0.02f, 0.85f, "%.2f", 0.02f);
            }
            ui.toggle("Ambient Occlusion (SSAO)", lighting.post.ambientOcclusion);
            if (lighting.post.ambientOcclusion) {
                ui.slider("SSAO Intensity", lighting.post.aoIntensity, 0.10f, 1.00f, "%.2f", 0.05f);
            }
            ui.slider("Color Saturation", lighting.post.saturation, 0.0f, 1.80f, "%.2f", 0.05f);
            ui.spacing(4.f);
            if (ui.button("Reset Scene Post Defaults"))
                act.resetSceneLook = true;
        } else if (activeTab == 2) {
            // --- Audio Tab ---
            for (std::size_t i = 0; i < audioBusCount; ++i) {
                ui.pushId(int(i));
                ui.beginSplitRow(0.74f, 34.f, 20.f);
                float pct = audio.volumes[i] * 100.f;
                if (ui.slider(kBusLabels[i], pct, 0.f, 100.f, "%.0f%%", 5.f)) {
                    audio.volumes[i] = pct * 0.01f;
                    act.audioChanged = true;
                }
                if (ui.toggle("Mute", audio.muted[i]))
                    act.audioChanged = true;
                ui.endRow();
                ui.popId();
            }
            ui.separator();
            int revIdx = int(audio.reverb);
            if (ui.cycle("Environment Reverb", revIdx, kReverbLabels)) {
                audio.reverb = ReverbPreset(revIdx);
                act.audioChanged = true;
            }
            if (ui.button("Play Test Chime"))
                act.playTestChime = true;
        } else {
            // --- Controls Tab ---
            if (ui.slider("Mouse Sensitivity", bindings.mouseSensitivity, 0.25f, 3.0f, "%.2fx", 0.05f))
                act.controlsChanged = true;
            if (ui.toggle("Invert Look Y", bindings.invertLookY))
                act.controlsChanged = true;
            if (ui.slider("Gamepad Deadzone", bindings.gamepadDeadzone, 0.05f, 0.35f, "%.2f", 0.01f))
                act.controlsChanged = true;
            ui.valueRow("Controller",
                        gamepadConnected ? (gamepadName.empty() ? "Connected" : gamepadName)
                                         : "Not Connected",
                        gamepadConnected ? Vec3{.45, .92, .55} : ui.theme().muted);
            ui.separator();

            const auto &actionList = bindings.actions();
            constexpr int kVisibleRows = 6;
            int maxScroll = std::max(0, int(actionList.size()) - kVisibleRows);
            if (std::abs(ui.input().scrollY) > 1e-4f)
                controlsScroll = std::clamp(controlsScroll + (ui.input().scrollY < 0.f ? 1 : -1),
                                            0, maxScroll);
            controlsScroll = std::clamp(controlsScroll, 0, maxScroll);

            int endRow = std::min(int(actionList.size()), controlsScroll + kVisibleRows);
            for (int r = controlsScroll; r < endRow; ++r) {
                const auto &actionName = actionList[size_t(r)];
                const auto *ab = bindings.find(actionName);
                if (!ab)
                    continue;
                bool listening = listeningAction == actionName && listeningSlot == 0;
                if (ui.keyBindButton("bind_" + actionName, actionName, ab->primary, listening)) {
                    if (listening) {
                        cancelListening();
                    } else {
                        listeningAction = actionName;
                        listeningSlot = 0;
                    }
                }
            }
            ui.beginRow(2, 26.f);
            if (ui.button("Scroll Bindings") && maxScroll > 0)
                controlsScroll = (controlsScroll + 1) % (maxScroll + 1);
            if (ui.button("Reset Defaults")) {
                bindings.resetDefaults();
                cancelListening();
                act.controlsChanged = true;
            }
            ui.endRow();
        }

        ui.endPanel();
    }

    // Footer bar anchored cleanly to bottom of settings panel (below the 56px reserved clip line).
    float footerY = py + panelH - 40.f;
    float pad = 14.f;
    ui.canvas().rect(px + pad, py + panelH - 50.f, panelW - 2.f * pad, 1.f, ui.theme().border,
                     0.18f);
    float innerW = panelW - 2.f * pad;
    int btnCount = gfx.settingsPath.empty() ? 4 : 5;
    float gap = 8.f;
    float btnW = (innerW - gap * float(btnCount - 1)) / float(btnCount);
    float bx = px + pad;

    if (ui.buttonAt("footer_resume", {bx, footerY, btnW, 28.f}, "Resume", true))
        act.resume = true;
    bx += btnW + gap;
    if (ui.buttonAt("footer_pause", {bx, footerY, btnW, 28.f},
                    pauseSimulation ? "Paused: ON" : "Paused: OFF", pauseSimulation))
        pauseSimulation = !pauseSimulation;
    bx += btnW + gap;
    if (ui.buttonAt("footer_restart", {bx, footerY, btnW, 28.f}, "Restart"))
        act.restartScene = true;
    bx += btnW + gap;
    if (!gfx.settingsPath.empty()) {
        if (ui.buttonAt("footer_save", {bx, footerY, btnW, 28.f}, "Save"))
            act.saveConfig = true;
        bx += btnW + gap;
    }
    if (ui.buttonAt("footer_quit", {bx, footerY, btnW, 28.f}, "Quit"))
        act.quitApp = true;

    return act;
}

} // namespace sos
