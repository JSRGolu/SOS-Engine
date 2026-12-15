#include "audio/AudioDevice.hpp"
#include "audio/SoundSynth.hpp"
#include "game/GameHost.hpp"
#include "game/SettingsCodec.hpp"
#include "game/SettingsMenu.hpp"
#include "game/UiContext.hpp"
#include "game/WindowSurface.hpp"
#include "input/GameWindowInput.hpp"
#include "render/DynamicScaler.hpp"
#include "render/FrameStats.hpp"
#include "render/HudOverlay.hpp"
#include "render/PresentPass.hpp"
#include "render/RenderTarget.hpp"
#include "render/Renderer.hpp"
#include <SFML/Window/Clipboard.hpp>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace sos {
namespace {

std::string fixed(double value, int digits) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(digits) << value;
    return out.str();
}

std::string pixels(PixelSize s) { return std::to_string(s.x) + "x" + std::to_string(s.y); }

Antialiasing effectiveAa(Antialiasing requested, int maxSamples) {
    if (requested == Antialiasing::Msaa4)
        return maxSamples >= 4 ? Antialiasing::Msaa4
                               : (maxSamples >= 2 ? Antialiasing::Msaa2 : Antialiasing::Off);
    if (requested == Antialiasing::Msaa2)
        return maxSamples >= 2 ? Antialiasing::Msaa2 : Antialiasing::Off;
    return requested;
}

void drawStats(HudCanvas &canvas, const FrameSize &f, const FrameStats &stats, Antialiasing activeAa,
               bool vsync, bool dynRes, const AudioTelemetry &audioStats, bool audioOpen) {
    auto ms = [&](GpuPass p) { return fixed(stats.gpuMs(p), 2); };
    float peakDb = audioStats.peakLinear > 1e-4f
                       ? 20.f * std::log10(audioStats.peakLinear)
                       : -80.f;
    std::string lines[] = {
        "Scene " + std::to_string(int(std::lround(f.renderScale * 100))) + "%" +
            (dynRes ? " DYN" : "") + "  " + pixels(f.scene) + "   Drawable " + pixels(f.drawable) +
            "   Window " + pixels(f.window) + "  x" + fixed(f.contentScale, 1),
        "Frame " + fixed(stats.medianMs(), 1) + " ms   p95 " + fixed(stats.p95Ms(), 1) +
            "   GPU Shadow " + ms(GpuPass::Shadow) + "  Scene " + ms(GpuPass::Scene) +
            "  Post " + ms(GpuPass::Present) + "  HUD " + ms(GpuPass::Hud),
        "Draws " + std::to_string(stats.lastDrawCalls) + " (Shad " +
            std::to_string(stats.lastShadowDrawCalls) + " Batch " +
            std::to_string(stats.lastInstancedBatches) + ")  Inst " +
            std::to_string(stats.lastRenderedInstances) + "  Tris " +
            std::to_string(stats.lastRenderedTriangles / 1000) + "K  Cull " +
            std::to_string(stats.lastCulledEntities) + "/" +
            std::to_string(stats.lastCulledChunks) + "  AA " + name(activeAa) +
            (vsync ? "  VSync" : ""),
        "Audio " + std::string(audioOpen ? "48kHz" : "OFF") + "  Voices " +
            std::to_string(audioStats.activeVoices) + "/" + std::to_string(AudioMixer::maxVoices) +
            "  Peak " + fixed(peakDb, 1) + " dB  DSP " + fixed(audioStats.dspMicros / 1000.0, 2) +
            " ms   F1 Settings  Shift+F3 Scale  F4 AA",
    };
    float y = float(f.window.y) - 104.f;
    canvas.roundedRect(16, y - 8.f, 750, 78, {.05, .065, .075}, 0.84f, 6.f, 1.f,
                       {.78, .86, .92}, 0.18f);
    for (auto &line : lines) {
        canvas.text(24, y, line, 1.f, {.86, .93, .82}, 1.f);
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

} // namespace

int GameHost::run(SceneManager &games, bool smoke) {
    SettingsAudioState audioState;
    if (!smoke && !settings.settingsPath.empty())
        SettingsCodec::loadFile(settings.settingsPath, settings, audioState, bindings);

    const std::string baseTitle = settings.windowTitle.empty() ? "SOS" : settings.windowTitle;
    const bool fullscreen = settings.mode == WindowMode::Fullscreen;
    sf::Window window(fullscreen ? sf::VideoMode::getDesktopMode()
                                 : sf::VideoMode(settings.width, settings.height),
                      baseTitle, fullscreen ? sf::Style::Fullscreen : sf::Style::Default,
                      sf::ContextSettings(24, 0, 0, 3, 3, sf::ContextSettings::Core));
    auto context = window.getSettings();
    if (!window.isOpen() || !(context.attributeFlags & sf::ContextSettings::Core) ||
        context.majorVersion * 10 + context.minorVersion < 33)
        throw std::runtime_error("OpenGL 3.3 Core required");
    window.setKeyRepeatEnabled(false);
    requestHighDpi(window, settings.highDpi);

    auto applyWindowPacing = [&] {
        bool vsync = !smoke && settings.vsync;
        window.setVerticalSyncEnabled(vsync);
        window.setFramerateLimit(!smoke && !vsync ? settings.frameCap : 0);
    };
    applyWindowPacing();

    GlFunctions gl;
    HudOverlay hud(gl);
    RenderTarget target(gl); // Owned here so scene switches keep the allocation.
    PresentPass present(gl);
    FrameStats stats(gl);
    DynamicScaler scaler;
    const int maxSamples = RenderTarget::maxSupportedSamples();
    GameWindowInput input(window);
    AudioDevice audioDevice(!smoke);
    std::unique_ptr<Renderer> renderer;

    UiContext ui;
    SettingsMenu settingsMenu;
    settingsMenu.pauseSimulation = settings.pauseOnSettingsMenu;
    bool audioUserCustomized = false;

    auto uiClickClip = SoundSynth::tone(620.f, 0.045f, WaveShape::Triangle, {0.003f, 0.02f, 0.2f, 0.02f}, 0.22f);
    auto uiToggleClip = SoundSynth::tone(780.f, 0.055f, WaveShape::Sine, {0.003f, 0.02f, 0.2f, 0.03f}, 0.20f);
    auto testChimeClip = SoundSynth::chime(std::array<float, 3>{523.25f, 659.25f, 783.99f}, 0.65f, 0.40f);

    ui.onSound = [&](UiSoundEvent ev) {
        if (smoke)
            return;
        if (ev == UiSoundEvent::Click)
            games.scene().audio.playOneShot(uiClickClip, 0.55f, 1.f, AudioBus::Ui);
        else if (ev == UiSoundEvent::Toggle)
            games.scene().audio.playOneShot(uiToggleClip, 0.55f, 1.f, AudioBus::Ui);
    };

    PostSettings sceneDefaultPost;

    auto load = [&](size_t index) {
        input.release();
        audioDevice.mixer().stopAll(0.015f, true);
        games.load(index);
        renderer = std::make_unique<Renderer>(gl);
        renderer->stats = &stats;
        renderer->linearOutput = true; // Render linear HDR for PresentPass.
        renderer->depthPrePass = settings.depthPrePass;
        auto &s = games.scene();
        sceneDefaultPost = s.lighting.post;
        s.audio.attach(&audioDevice.mixer());
        if (audioUserCustomized) {
            applyAudioSettings(s.audio, audioState);
        } else {
            for (std::size_t i = 0; i < audioBusCount; ++i) {
                audioState.volumes[i] = s.audio.busVolume(AudioBus(i));
                audioState.muted[i] = s.audio.busMuted(AudioBus(i));
            }
            audioState.reverb = s.audio.reverb();
        }
        renderer->observe(s.terrain);
        for (auto &c : s.terrain.residents())
            renderer->upload(c.coord, ChunkMesher::build(c, s.terrain.router.seeds()));
        window.setTitle(games.count() > 1 ? (baseTitle + "  /  " + games.title()) : baseTitle);
    };

    std::string selector;
    for (size_t i = 0; i < std::min<size_t>(9, games.count()); ++i)
        selector += std::to_string(i + 1) + " " + games.title(i) + "    ";
    selector += "R Restart";
    if (settings.settingsMenu)
        selector += "    F1/Esc Settings";

    load(0);
    scaler.reset(settings.resolvedScale(1));

    sf::Clock clock;
    unsigned frameNumber = 0;
    bool overlay = false;
    std::optional<float> chosenScale;
    if (settings.renderScale > 0.f)
        chosenScale = settings.resolvedScale(1);
    Antialiasing chosenAa = settings.antialiasing;
    float lastMouseX = 0.f, lastMouseY = 0.f;

    for (;;) {
        bool uiMouse = settingsMenu.open || ui.wantsMouseAt(lastMouseX, lastMouseY);
        bool uiKey = settingsMenu.open || ui.wantCaptureKeyboard();
        auto frame = input.poll(games.scene().rig.mode == CameraMode::FirstPerson, uiMouse, uiKey,
                                settingsMenu.isListening(), &bindings);
        lastMouseX = float(frame.game.mouseX);
        lastMouseY = float(frame.game.mouseY);

        if (frame.close)
            break;

        bool deliverEscapeToUi = false;
        if (settingsMenu.isListening()) {
            if (frame.cancelBinding || frame.escapePressed)
                settingsMenu.cancelListening();
            else if (frame.capturedBinding)
                settingsMenu.applyCapturedBinding(bindings, *frame.capturedBinding);
        } else {
            if (settings.settingsMenu && !smoke && frame.toggleMenu) {
                settingsMenu.open = !settingsMenu.open;
                if (settingsMenu.open)
                    input.release();
            } else if (frame.escapePressed) {
                if (settingsMenu.open) {
                    settingsMenu.open = false;
                } else if (ui.wantsEscape()) {
                    deliverEscapeToUi = true;
                } else if (settings.settingsMenu && !smoke) {
                    settingsMenu.open = true;
                    input.release();
                }
            }
        }

        if (settings.debugOverlay) {
            overlay ^= frame.toggleStats;
            if (frame.cycleScale) {
                float current = chosenScale.value_or(settings.resolvedScale(1));
                size_t k = 0;
                while (k < GraphicsSettings::scales.size() && GraphicsSettings::scales[k] != current)
                    ++k;
                chosenScale = GraphicsSettings::scales[(k + 1) % GraphicsSettings::scales.size()];
                overlay = true;
            }
            if (frame.cycleAa) {
                chosenAa = Antialiasing((int(chosenAa) + 1) % 4);
                settings.antialiasing = chosenAa;
                overlay = true;
            }
        }
        if (settings.enableHostHotkeys && frame.selection && *frame.selection < games.count()) {
            load(*frame.selection);
            clock.restart();
            continue;
        }
        if (settings.enableHostHotkeys && frame.restart) {
            load(games.index());
            clock.restart();
            continue;
        }

        auto &s = games.scene();
        double dt = clock.restart().asSeconds();
        double stepDt = smoke ? 1. / 60 : dt;
        bool simPaused = settingsMenu.open && settingsMenu.pauseSimulation;
        if (!simPaused) {
            s.tick(stepDt, frame.game);
            renderer->advanceTime(stepDt);
        }
        if (s.takeRequestedQuit())
            break;
        if (auto nextSceneName = s.takeRequestedScene(); nextSceneName && !nextSceneName->empty()) {
            for (size_t i = 0; i < games.count(); ++i) {
                if (games.title(i) == *nextSceneName) {
                    load(i);
                    clock.restart();
                    break;
                }
            }
            continue;
        }
        s.audio.sync(s, stepDt);

        auto size = window.getSize();
        if (!size.x || !size.y) {
            sf::sleep(sf::milliseconds(16));
            continue;
        }
        stats.beginFrame();
        auto drawable = drawablePixels(window);
        PixelSize windowSize{size.x, size.y};
        float scale = settings.resolvedScale(double(drawable.x) / size.x);
        if (settings.dynamicResolution && !chosenScale && !smoke) {
            double gpuSceneMs = stats.gpuMs(GpuPass::Shadow) + stats.gpuMs(GpuPass::Scene) +
                                stats.gpuMs(GpuPass::Present);
            scale = scaler.update(gpuSceneMs, settings.targetGpuMs);
        }
        if (chosenScale)
            scale = *chosenScale;

        Antialiasing activeAa = effectiveAa(chosenAa, maxSamples);
        if (smoke) {
            scale = GraphicsSettings::scales[(frameNumber / 10) % GraphicsSettings::scales.size()];
            activeAa = effectiveAa(Antialiasing((frameNumber / 20) % 4), maxSamples);
        }
        auto frameSize = FrameSize::make(windowSize, drawable, scale);

        // Render linear HDR world into the (optionally multisampled) scene target.
        target.resize(frameSize.scene, msaaSamples(activeAa), true);
        target.bind();
        renderer->cleanup(8);
        renderer->render(s.rig.camera, {}, frameSize, 3, false, &s);

        stats.begin(GpuPass::Present);
        target.resolve(s.lighting.post.ambientOcclusion);
        present.run(target, 0, frameSize, s.rig.projection, s.lighting.post,
                    activeAa == Antialiasing::Fxaa);

        gl.BindFramebuffer(DrawFramebuffer, 0);
        stats.begin(GpuPass::Hud);
        HudCanvas canvas;
        UiInput uiIn;
        uiIn.mouseX = float(frame.game.mouseX);
        uiIn.mouseY = float(frame.game.mouseY);
        uiIn.mouseDown = frame.game.mouseLeft.down;
        uiIn.mousePressed = frame.game.mouseLeft.pressed;
        uiIn.mouseReleased = frame.game.mouseLeft.released;
        uiIn.mouseRightDown = frame.game.mouseRight.down;
        uiIn.mouseRightPressed = frame.game.mouseRight.pressed;
        uiIn.mouseRightReleased = frame.game.mouseRight.released;
        uiIn.scrollY = float(frame.game.scrollY);
        uiIn.navUp = frame.navUp;
        uiIn.navDown = frame.navDown;
        uiIn.navLeft = frame.navLeft;
        uiIn.navRight = frame.navRight;
        uiIn.navAccept = frame.navAccept;
        uiIn.windowWidth = float(size.x);
        uiIn.windowHeight = float(size.y);
        uiIn.dt = float(stepDt);
        uiIn.textEntered = frame.textEntered;
        uiIn.keyBackspace = frame.keyBackspace;
        uiIn.keyDelete = frame.keyDelete;
        uiIn.keyEnter = frame.keyEnter;
        uiIn.keyEscape = deliverEscapeToUi;
        uiIn.keyTab = frame.keyTab;
        uiIn.keyHome = frame.keyHome;
        uiIn.keyEnd = frame.keyEnd;
        uiIn.keyCopy = frame.keyCopy;
        uiIn.keyPaste = frame.keyPaste;
        uiIn.keySelectAll = frame.keySelectAll;
        if (frame.keyPaste)
            uiIn.clipboardText = sf::Clipboard::getString().toAnsiString();
        uiIn.onSetClipboard = [](std::string_view text) {
            sf::Clipboard::setString(std::string(text));
        };

        ui.beginFrame(canvas, uiIn);
        s.drawHud(canvas);
        ui.setHostBlocked(settingsMenu.open);
        s.drawUi(ui);
        ui.setHostBlocked(false);
        if (settings.showHostBar)
            canvas.text(24, float(size.y) - 16, selector, 1.f, {.94, .95, .86}, 0.92f);
        stats.targetBytes = target.bytes() + present.bytes() + renderer->auxTargetBytes();
        if (overlay)
            drawStats(canvas, frameSize, stats, activeAa, !smoke && settings.vsync,
                      settings.dynamicResolution && !chosenScale,
                      audioDevice.mixer().telemetry(), audioDevice.isOutputOpen());

        bool quitRequested = false;
        bool restartRequested = false;
        if (settingsMenu.open) {
            canvas.pushLayer(300);
            auto actions = settingsMenu.draw(ui, settings, chosenScale, chosenAa, overlay,
                                             s.lighting, audioState, bindings,
                                             frame.game.gamepadConnected, frame.game.gamepadName);
            canvas.popLayer();
            if (actions.graphicsChanged) {
                settings.renderScale = chosenScale.value_or(GraphicsSettings::AutomaticScale);
                applyWindowPacing();
                renderer->depthPrePass = settings.depthPrePass;
            }
            if (actions.audioChanged) {
                audioUserCustomized = true;
                applyAudioSettings(s.audio, audioState);
            }
            if (actions.playTestChime)
                s.audio.playOneShot(testChimeClip, 0.8f, 1.f, AudioBus::Ui);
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
        hud.draw(canvas, frameSize);
        stats.end();
        window.display();
        stats.endFrame(dt * 1000);

        if (quitRequested)
            break;
        if (restartRequested) {
            load(games.index());
            clock.restart();
            continue;
        }
        if (smoke) {
            if (glGetError() != GL_NO_ERROR)
                throw std::runtime_error("Scene draw failed");
            ++frameNumber;
            if (frameNumber == 90)
                break;
            if (frameNumber % 30 == 0)
                load((games.index() + 1) % games.count());
        }
    }

    if (!smoke && !settings.settingsPath.empty())
        SettingsCodec::saveFile(settings.settingsPath, settings, audioState, bindings);

    if (smoke)
        std::cout << "PASS native scene host: 90 HDR frames across 100/85/75/50% scale and "
                     "Off/MSAA2/MSAA4/FXAA, two scene transitions, GL_NO_ERROR\n";
    return 0;
}

} // namespace sos
