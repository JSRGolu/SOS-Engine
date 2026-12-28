#include "assets/AssetPaths.hpp"
#include "audio/AudioEngine.hpp"
#include "core/Profile.hpp"
#include "game/GameHost.hpp"
#include "game/SettingsCodec.hpp"
#include "game/SettingsMenu.hpp"
#include "game/UiContext.hpp"
#include "platform/SdlInput.hpp"
#include "platform/SdlWindow.hpp"
#include "render/FilamentHudRenderer.hpp"
#include "render/FilamentRenderer.hpp"
#include "render/FrameStats.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace sos {
namespace {

std::string fixed(double value, int digits) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(digits) << value;
    return out.str();
}

std::string pixels(PixelSize s) { return std::to_string(s.x) + "x" + std::to_string(s.y); }

void drawStats(HudCanvas &canvas, const FrameSize &f, const FrameStats &st,
               const std::string &backend, Antialiasing activeAa, bool vsync, bool audioOpen) {
    std::string lines[] = {
        "Filament (" + backend + ")  Scene " +
            std::to_string(int(std::lround(f.renderScale * 100))) + "%  " + pixels(f.scene) +
            "   Drawable " + pixels(f.drawable) + "   Window " + pixels(f.window) + "  x" +
            fixed(f.contentScale, 1),
        fixed(st.fps, 1) + " FPS   Frame " + fixed(st.frameMs, 2) + " ms (avg " +
            fixed(st.avgFrameMs, 2) + " ms)   AA " + name(activeAa) + (vsync ? "  VSync" : ""),
        "CPU  Sim " + fixed(st.simMs, 2) + " ms   Phys " + fixed(st.physicsMs, 2) +
            " ms   Nav " + fixed(st.navMs, 2) + " ms   Render " + fixed(st.renderCpuMs, 2) +
            " ms   UI " + fixed(st.uiMs, 2) + " ms",
        "GPU  Draws " + std::to_string(st.drawCalls) + "   Tris " +
            std::to_string(st.triangles) + "   Entities " + std::to_string(st.entityCount) +
            "   Rebuilds " + std::to_string(st.renderRebuilds) + "   Inst " +
            std::to_string(st.activeInstances) + "   VFX " + std::to_string(st.activeParticles) +
            "/" + std::to_string(st.activeTrails),
        "Audio " + std::string(audioOpen ? "miniaudio" : "HEADLESS") + "  Voices " +
            std::to_string(st.activeAudioVoices) + "  Peak " + fixed(st.audioPeakDb, 1) +
            " dB   F1 Settings  Shift+F3 Scale  F4 AA",
    };
    const float boxH = 96.f;
    const float boxW = std::min(760.f, std::max(420.f, float(f.window.x) - 32.f));
    float y = std::max(16.f, float(f.window.y) - 122.f);
    canvas.roundedRect(16, y - 8.f, boxW, boxH, {.05f, .065f, .075f}, 0.86f, 6.f, 1.f,
                       {.78f, .86f, .92f}, 0.18f);
    for (auto &line : lines) {
        canvas.text(24, y, line, 1.f, {.86f, .93f, .82f}, 1.f);
        y += 16.f;
    }
}

void applyAudioSettings(SceneAudio &sceneAudio, const SettingsAudioState &st) {
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        sceneAudio.setBusVolume(AudioBus(i), st.volumes[i]);
        sceneAudio.setBusMuted(AudioBus(i), st.muted[i]);
    }
    sceneAudio.setReverb(st.reverb);
}

std::string resolveDefaultUiClip(const std::filesystem::path &resRoot, std::string_view stem) {
    std::error_code ec;
    for (const char *ext : {".ogg", ".wav"}) {
        auto rel = std::filesystem::path("assets") / "audio" / (std::string(stem) + ext);
        if (std::filesystem::exists(resRoot / rel, ec))
            return AssetPaths::pathToUtf8(resRoot / rel);
        if (std::filesystem::exists(rel, ec))
            return AssetPaths::pathToUtf8(rel);
    }
    return {};
}

} // namespace

int GameHost::run(SceneManager &games, bool smoke) {
    SettingsAudioState audioState;
    bool loadedSettings = false;
    if (!smoke && !settings.settingsPath.empty())
        loadedSettings =
            SettingsCodec::loadFile(settings.settingsPath, settings, audioState, bindings);

    const std::string baseTitle = settings.windowTitle.empty() ? "SOS" : settings.windowTitle;
    const bool fullscreen = settings.mode == WindowMode::Fullscreen;
    SdlWindow window(baseTitle, settings.width, settings.height, fullscreen, settings.highDpi);
    if (!window.isOpen())
        throw std::runtime_error("Failed to create SDL3 window");

    auto resRoot = executablePath_.empty()
                       ? AssetPaths::resourceRoot()
                       : AssetPaths::resourceRoot(AssetPaths::utf8ToPath(executablePath_));
    if (!std::filesystem::exists(resRoot / "materials" / "sos_standard_pbr.filamat")) {
        auto cwd = std::filesystem::current_path();
        if (std::filesystem::exists(cwd / "materials" / "sos_standard_pbr.filamat"))
            resRoot = cwd;
    }

    SdlInput input(window);
    FilamentRendererConfig rcfg;
    rcfg.nativeWindow = window.nativeWindowHandle();
    rcfg.width = window.drawableSize().x;
    rcfg.height = window.drawableSize().y;
    rcfg.materialsDir = AssetPaths::pathToUtf8(resRoot / "materials");
    FilamentRenderer renderer(rcfg);
    if (!renderer.valid())
        throw std::runtime_error("Failed to initialize FilamentRenderer");

    AudioEngine audioEngine(!smoke);
    audioEngine.setAssetRoot(AssetPaths::pathToUtf8(resRoot));

    HostUiSoundClips resolvedUiClips = uiClips_;
    if (resolvedUiClips.hover.empty())
        resolvedUiClips.hover = resolveDefaultUiClip(resRoot, "ui_hover");
    if (resolvedUiClips.click.empty())
        resolvedUiClips.click = resolveDefaultUiClip(resRoot, "ui_click");
    if (resolvedUiClips.toggle.empty())
        resolvedUiClips.toggle = resolveDefaultUiClip(resRoot, "ui_toggle");
    if (resolvedUiClips.slider.empty())
        resolvedUiClips.slider = resolveDefaultUiClip(resRoot, "ui_slider");
    if (resolvedUiClips.testChime.empty())
        resolvedUiClips.testChime = resolveDefaultUiClip(resRoot, "ui_chime");

    UiContext ui;
    ui.onSound = [&](UiSoundEvent evSound) {
        std::string_view clip;
        float vol = 0.5f;
        switch (evSound) {
        case UiSoundEvent::Hover:
            clip = resolvedUiClips.hover;
            vol = 0.25f;
            break;
        case UiSoundEvent::Click:
            clip = resolvedUiClips.click;
            vol = 0.65f;
            break;
        case UiSoundEvent::Toggle:
            clip = resolvedUiClips.toggle;
            vol = 0.60f;
            break;
        case UiSoundEvent::Slider:
            clip = resolvedUiClips.slider;
            vol = 0.35f;
            break;
        }
        if (!clip.empty())
            audioEngine.playOneShot(clip, vol, 1.0f, AudioBus::Ui);
    };

    SettingsMenu settingsMenu;
    settingsMenu.pauseSimulation = settings.pauseOnSettingsMenu;
    bool audioUserCustomized = loadedSettings;

    PostSettings sceneDefaultPost;
    auto load = [&](std::size_t index) {
        input.releaseMouse();
        audioEngine.stopAll(0.015f, true);
        games.load(index);
        auto &s = games.scene();
        sceneDefaultPost = s.lighting.post;
        if (s.audio.assetRoot().empty())
            s.audio.setAssetRoot(AssetPaths::pathToUtf8(resRoot));
        s.audio.attach(&audioEngine);
        if (audioUserCustomized) {
            applyAudioSettings(s.audio, audioState);
        } else {
            for (std::size_t i = 0; i < audioBusCount; ++i) {
                audioState.volumes[i] = s.audio.busVolume(AudioBus(i));
                audioState.muted[i] = s.audio.busMuted(AudioBus(i));
            }
            audioState.reverb = s.audio.reverb();
        }
        window.setTitle(games.count() > 1 ? (baseTitle + "  /  " + games.title()) : baseTitle);
    };

    std::string selector;
    for (std::size_t i = 0; i < std::min<std::size_t>(9, games.count()); ++i)
        selector += std::to_string(i + 1) + " " + games.title(i) + "    ";
    selector += "R Restart";
    if (settings.settingsMenu)
        selector += "    F1/Esc Settings";

    load(0);

    using clock = std::chrono::steady_clock;
    auto prevTime = clock::now();
    unsigned frameNumber = 0;
    bool overlay = false;
    std::optional<float> chosenScale;
    if (settings.renderScale > 0.f)
        chosenScale = settings.resolvedScale(window.contentScale());
    Antialiasing chosenAa = settings.antialiasing;
    float lastMouseX = 0.f, lastMouseY = 0.f;
    double lastFrameMs = 16.6;
    FrameStatsTracker statsTracker;
    RenderStats lastRenderStats{};

    for (;;) {
        SOS_PROFILE_FRAME();
        auto now = clock::now();
        double dt = std::chrono::duration<double>(now - prevTime).count();
        prevTime = now;
        dt = std::clamp(dt, 0.0001, 0.1);
        lastFrameMs = dt * 1000.0;
        double stepDt = smoke ? (1.0 / 60.0) : dt;

        bool deliverEscapeToUi = false;
        SdlFrameEvents ev{};
        {
            SOS_PROFILE_SCOPE_N("GameHost::input");
            bool uiMouse = settingsMenu.open || ui.wantsMouseAt(lastMouseX, lastMouseY);
            bool uiKey = settingsMenu.open || ui.wantCaptureKeyboard();
            bool captureMouse = (games.scene().rig.mode == CameraMode::FirstPerson) && !uiMouse;
            const bool wasListening = settingsMenu.open && settingsMenu.isListening();

            ev = input.poll(float(stepDt), captureMouse, uiMouse, uiKey, &bindings, wasListening);
            lastMouseX = float(ev.game.mouseX);
            lastMouseY = float(ev.game.mouseY);

            if (ev.quitRequested)
                break;
            if (ev.focusLost)
                input.releaseMouse();
            if (ev.resized) {
                PixelSize drawSz = window.drawableSize();
                renderer.resizeSwapChain(drawSz.x, drawSz.y);
            }

            if (wasListening) {
                if (ev.escapePressed)
                    settingsMenu.cancelListening();
                else if (ev.capturedBinding)
                    settingsMenu.applyCapturedBinding(bindings, *ev.capturedBinding);
            } else if (ev.toggleMenu && settings.settingsMenu && !smoke) {
                settingsMenu.open = !settingsMenu.open;
                if (settingsMenu.open)
                    input.releaseMouse();
            } else if (ev.escapePressed) {
                if (settingsMenu.open) {
                    settingsMenu.open = false;
                } else if (ui.wantsEscape()) {
                    deliverEscapeToUi = true;
                } else if (settings.settingsMenu && !smoke) {
                    settingsMenu.open = true;
                    input.releaseMouse();
                }
            }

            if (settings.debugOverlay) {
                overlay ^= ev.toggleStats;
                if (ev.cycleScale) {
                    float current =
                        chosenScale.value_or(settings.resolvedScale(window.contentScale()));
                    std::size_t k = 0;
                    while (k < GraphicsSettings::scales.size() &&
                           GraphicsSettings::scales[k] != current)
                        ++k;
                    chosenScale =
                        GraphicsSettings::scales[(k + 1) % GraphicsSettings::scales.size()];
                    settings.renderScale = *chosenScale;
                    overlay = true;
                }
                if (ev.cycleAa) {
                    chosenAa = Antialiasing((int(chosenAa) + 1) % 4);
                    settings.antialiasing = chosenAa;
                    overlay = true;
                }
            }
            if (settings.enableHostHotkeys && ev.selection && *ev.selection < games.count()) {
                load(*ev.selection);
                prevTime = clock::now();
                continue;
            }
            if (settings.enableHostHotkeys && ev.restart) {
                load(games.index());
                prevTime = clock::now();
                continue;
            }
        }

        auto &s = games.scene();
        bool simPaused = settingsMenu.open && settingsMenu.pauseSimulation;
        if (!simPaused) {
            s.tick(stepDt, ev.game);
        }
        if (s.takeRequestedQuit())
            break;
        if (auto nextSceneName = s.takeRequestedScene(); nextSceneName && !nextSceneName->empty()) {
            for (std::size_t i = 0; i < games.count(); ++i) {
                if (games.title(i) == *nextSceneName) {
                    load(i);
                    prevTime = clock::now();
                    break;
                }
            }
            continue;
        }
        s.audio.sync(s, stepDt);

        if (window.isMinimized()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        PixelSize winSz = window.windowSize();

        float scale = chosenScale.value_or(settings.resolvedScale(window.contentScale()));
        if (smoke)
            scale = GraphicsSettings::scales[(frameNumber / 10) % GraphicsSettings::scales.size()];
        auto frameSize = window.frameSize(scale);
        {
            const bool useFxaa = (chosenAa == Antialiasing::Fxaa);
            const bool useMsaa =
                (chosenAa == Antialiasing::Msaa2 || chosenAa == Antialiasing::Msaa4);
            renderer.setAntialiasing(useFxaa, useMsaa, msaaSamples(chosenAa),
                                     s.lighting.post.taaEnabled);
            renderer.setRenderScale(scale);
        }

        FrameStats frameStats = statsTracker.sample(lastFrameMs);
        frameStats.drawCalls = lastRenderStats.drawCalls;
        frameStats.triangles = lastRenderStats.triangles;
        frameStats.renderRebuilds = lastRenderStats.rebuildCount;
        frameStats.activeInstances = lastRenderStats.activeInstances;
        frameStats.activeParticles = lastRenderStats.activeParticles;
        frameStats.activeTrails = lastRenderStats.activeTrails;
        {
            std::uint32_t activeEnts = 0;
            for (auto h : s.registry().view<IdComponent>(entt::exclude<PendingDestroyComponent>)) {
                (void)h;
                ++activeEnts;
            }
            frameStats.entityCount = activeEnts;
        }
        const auto audioStats = audioEngine.telemetry();
        frameStats.activeAudioVoices = audioStats.activeVoices;
        frameStats.audioPeakDb = audioStats.peakDb;

        HudCanvas canvas;
        bool quitRequested = false;
        bool restartRequested = false;
        {
            SOS_PROFILE_SCOPE_N("GameHost::uiAndHud");
            UiInput uiIn = ev.ui;
            uiIn.windowWidth = float(winSz.x);
            uiIn.windowHeight = float(winSz.y);
            uiIn.dt = float(stepDt);
            uiIn.keyEscape = deliverEscapeToUi;
            if (uiIn.keyPaste)
                uiIn.clipboardText = window.clipboardText();
            uiIn.onSetClipboard = [&](std::string_view text) { window.setClipboardText(text); };

            ui.beginFrame(canvas, uiIn);
            s.drawHud(canvas);
            ui.setHostBlocked(settingsMenu.open);
            s.drawUi(ui);
            ui.setHostBlocked(false);
            if (settings.showHostBar)
                canvas.text(24, float(winSz.y) - 16, selector, 1.f, {.94f, .95f, .86f}, 0.92f);
            if (overlay)
                drawStats(canvas, frameSize, frameStats, renderer.backendName(), chosenAa,
                          !smoke && settings.vsync, audioEngine.isDeviceOpen());

            if (settingsMenu.open) {
                canvas.pushLayer(300);
                auto actions = settingsMenu.draw(ui, settings, chosenScale, chosenAa, overlay,
                                                 s.lighting, audioState, bindings,
                                                 ev.game.gamepadConnected, ev.game.gamepadName);
                canvas.popLayer();
                if (actions.graphicsChanged)
                    settings.renderScale = chosenScale.value_or(GraphicsSettings::AutomaticScale);
                if (actions.audioChanged) {
                    audioUserCustomized = true;
                    applyAudioSettings(s.audio, audioState);
                }
                if (actions.playTestChime) {
                    std::string_view chime = !resolvedUiClips.testChime.empty()
                                                 ? std::string_view(resolvedUiClips.testChime)
                                                 : std::string_view(resolvedUiClips.click);
                    if (!chime.empty())
                        audioEngine.playOneShot(chime, 0.75f, 1.0f, AudioBus::Ui);
                }
                if (actions.resetSceneLook)
                    s.lighting.post = sceneDefaultPost;
                if (actions.saveConfig && !settings.settingsPath.empty())
                    SettingsCodec::saveFile(settings.settingsPath, settings, audioState, bindings);
                if (actions.resume)
                    settingsMenu.open = false;
                if (actions.restartScene) {
                    settingsMenu.open = false;
                    restartRequested = true;
                }
                if (actions.quitApp)
                    quitRequested = true;
            }
            ui.endFrame();
        }

        {
            SOS_PROFILE_SCOPE_N("GameHost::render");
            renderer.renderScene(s, s.rig.camera, s.rig.projection, frameSize, float(stepDt),
                                 ViewportShadingMode::Rendered, nullptr,
                                 [&](filament::View &ov, FilamentHudRenderer &hud) {
                                     hud.draw(ov, canvas, frameSize);
                                 });
        }
        lastRenderStats = renderer.lastStats();

        if (quitRequested)
            break;
        if (restartRequested) {
            load(games.index());
            prevTime = clock::now();
            continue;
        }
        if (smoke) {
            ++frameNumber;
            if (frameNumber == 90)
                break;
            if (frameNumber % 30 == 0)
                load((games.index() + 1) % games.count());
        } else if (!settings.vsync && settings.frameCap > 0) {
            auto targetDur = std::chrono::duration<double>(1.0 / double(settings.frameCap));
            auto elapsed = clock::now() - now;
            if (elapsed < targetDur)
                std::this_thread::sleep_for(targetDur - elapsed);
        }
    }

    if (!smoke && !settings.settingsPath.empty())
        SettingsCodec::saveFile(settings.settingsPath, settings, audioState, bindings);

    if (smoke)
        std::cout << "PASS native scene host (Filament " << renderer.backendName()
                  << "): 90 frames, two scene transitions\n";
    return 0;
}

} // namespace sos
