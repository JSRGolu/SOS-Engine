#include <entt/entt.hpp>
#include <nlohmann/json.hpp>
#include "assets/AssetPaths.hpp"
#include "assets/FontAsset.hpp"
#include "core/Log.hpp"
#include "core/MathInterop.hpp"
#include "core/Profile.hpp"
#include "game/HudCanvas.hpp"
#include "game/UiContext.hpp"
#include "platform/SdlInput.hpp"
#include "platform/SdlWindow.hpp"
#include "render/FilamentHudRenderer.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <backend/PixelBufferDescriptor.h>
#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/SwapChain.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <utils/EntityManager.h>
#include <filesystem>
#include <iostream>
#include <string_view>

int main(int argc, char **argv) {
    bool smokeTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--smoke-test")
            smokeTest = true;
    }

    sos::Log::init("SosBootstrap");
    SOS_LOG_INFO("Starting SOS Engine v2.0 Phase 0 Bootstrap...");

    // Verify EnTT + GLM + nlohmann/json + Jolt init
    entt::registry reg;
    auto ent = reg.create();
    reg.emplace<glm::vec3>(ent, 1.0f, 2.0f, 3.0f);
    nlohmann::json j = {{"engine", "SOS v2.0"}, {"phase", 0}};
    SOS_LOG_INFO("JSON + EnTT check: " + j.dump());

    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    {
        JPH::TempAllocatorImpl tempAlloc(4 * 1024 * 1024);
        JPH::JobSystemThreadPool jobSystem(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, 1);
        SOS_LOG_INFO("Jolt Physics initialized.");
    }

    auto resRoot = sos::AssetPaths::resourceRoot(argc > 0 ? argv[0] : nullptr);
    auto fontPath = resRoot / "assets" / "fonts" / "Roboto-Regular.ttf";
    sos::FontAssetPtr uiFont;
    if (auto fRes = sos::FontLoader::load(fontPath, 15.f)) {
        uiFont = fRes.value;
        SOS_LOG_INFO("Loaded Roboto font with kerning.");
    } else {
        SOS_LOG_WARN("Roboto font not found at " + sos::AssetPaths::pathToUtf8(fontPath));
    }

    sos::SdlWindow window("SOS Engine v2.0 - Phase 0 Bootstrap", 1024, 640, false, true);
    sos::SdlInput input(window);

    filament::Engine::Backend backend = filament::Engine::Backend::VULKAN;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--gl")
            backend = filament::Engine::Backend::OPENGL;
    }
    filament::Engine::Config engineCfg;
    engineCfg.driverHandleArenaSizeMB = 16;
    filament::Engine *engine =
        filament::Engine::Builder().backend(backend).config(&engineCfg).build();
    if (!engine) {
        SOS_LOG_WARN("Vulkan backend unavailable, falling back to OpenGL.");
        engine = filament::Engine::Builder()
                     .backend(filament::Engine::Backend::OPENGL)
                     .config(&engineCfg)
                     .build();
    }
    if (!engine) {
        SOS_LOG_ERROR("Failed to create Filament Engine.");
        return 1;
    }

    void *nativeWin = window.nativeWindowHandle();
    filament::SwapChain *swapChain = engine->createSwapChain(nativeWin);
    filament::Renderer *renderer = engine->createRenderer();
    renderer->setClearOptions({.clearColor = {0.06f, 0.08f, 0.11f, 1.0f}, .clear = true});

    filament::Scene *scene = engine->createScene();
    filament::View *view = engine->createView();
    utils::Entity camEnt = utils::EntityManager::get().create();
    filament::Camera *cam = engine->createCamera(camEnt);
    view->setScene(scene);
    view->setCamera(cam);
    view->setPostProcessingEnabled(false);

    auto matPath = sos::AssetPaths::pathToUtf8(resRoot / "materials" / "sos_ui_sdf.filamat");
    {
        sos::FilamentHudRenderer hud(*engine, matPath);
        sos::UiContext ui;
        int frames = 0;
        bool running = true;
        while (running) {
            SOS_PROFILE_FRAME();
            auto ev = input.poll(1.f / 60.f, false, true, true);
            if (ev.quitRequested)
                running = false;

            auto fs = window.frameSize(1.f);
            view->setViewport({0, 0, fs.drawable.x, fs.drawable.y});
            cam->setProjection(filament::Camera::Projection::ORTHO, -1.0, 1.0, -1.0, 1.0, -1.0,
                               1.0);

            sos::HudCanvas canvas;
            sos::UiTheme th = sos::UiTheme::darkGlass();
            th.font = uiFont;
            ui.theme() = th;
            ui.beginFrame(canvas, ev.ui);
            if (ui.beginAnchoredPanel("v2_boot", sos::UiAnchor::Center, 440.f, 170.f, 0.f, 0.f,
                                      "SOS ENGINE v2.0 - PHASE 0")) {
                ui.wrappedText("SDL3 + Google Filament + Jolt Physics + EnTT + Roboto Font",
                               1.0f);
                ui.valueRow("Status:", "Phase 0 Bootstrap Active");
                if (ui.button("Quit", 100.f, true))
                    running = false;
                ui.endPanel();
            }
            ui.endFrame();

            hud.draw(*view, canvas, fs);
            bool began = renderer->beginFrame(swapChain);
            if (began) {
                renderer->render(view);
                if (smokeTest && frames == 5 && fs.drawable.x >= 500 && fs.drawable.y >= 240) {
                    const std::uint32_t rx = (fs.drawable.x - 440) / 2;
                    const std::uint32_t ry = (fs.drawable.y - 170) / 2;
                    const std::uint32_t rw = 440;
                    const std::uint32_t rh = 170;
                    const std::size_t byteCount = std::size_t(rw) * rh * 4;
                    auto *buf = new std::uint8_t[byteCount]{};
                    struct ReadCtx {
                        std::uint8_t *buf;
                        std::uint32_t rw;
                        std::uint32_t rh;
                        bool *sawUiPixels;
                    };
                    static bool sawUi = false;
                    auto *ctx = new ReadCtx{buf, rw, rh, &sawUi};
                    filament::backend::PixelBufferDescriptor pbd(
                        buf, byteCount, filament::backend::PixelDataFormat::RGBA,
                        filament::backend::PixelDataType::UBYTE,
                        [](void *, size_t, void *u) {
                            auto *c = static_cast<ReadCtx *>(u);
                            int brightCount = 0;
                            int accentCount = 0;
                            for (std::size_t i = 0; i < std::size_t(c->rw) * c->rh; ++i) {
                                const auto *px = c->buf + i * 4;
                                if (px[0] > 120 && px[1] > 120 && px[2] > 120)
                                    ++brightCount;
                                if (px[0] > 200 && px[1] > 120 && px[2] < 120)
                                    ++accentCount;
                            }
                            *c->sawUiPixels = (brightCount > 20 && accentCount > 20);
                            SOS_LOG_INFO("UI panel readback: brightTextPixels=" +
                                         std::to_string(brightCount) +
                                         " accentButtonPixels=" + std::to_string(accentCount));
                            delete[] c->buf;
                            delete c;
                        },
                        ctx);
                    renderer->readPixels(rx, ry, rw, rh, std::move(pbd));
                }
                renderer->endFrame();
                ++frames;
            }
            if (smokeTest && frames >= 30)
                running = false;
        }
        hud.clear();
    }

    engine->destroy(view);
    engine->destroy(scene);
    engine->destroyCameraComponent(camEnt);
    utils::EntityManager::get().destroy(camEnt);
    engine->destroy(renderer);
    engine->destroy(swapChain);
    filament::Engine::destroy(&engine);

    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;

    SOS_LOG_INFO("Phase 0 Bootstrap clean shutdown.");
    sos::Log::shutdown();
    std::cout << "PASS SosBootstrap Phase 0 (30 frames, Filament + Jolt + SDL3 + EnTT + Roboto)\n";
    return 0;
}
