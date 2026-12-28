#include "assets/AssetPaths.hpp"
#include "assets/FontAsset.hpp"
#include "game/HudCanvas.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "platform/SdlInput.hpp"
#include "platform/SdlWindow.hpp"
#include "render/DebugDraw.hpp"
#include "render/FilamentHudRenderer.hpp"
#include "render/FilamentRenderer.hpp"
#include "render/FrameSize.hpp"
#include "render/MaterialAsset.hpp"
#include "render/Projection.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <backend/PixelBufferDescriptor.h>
#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

int main(int argc, char **argv) try {
    using namespace sos;

    bool preferGl = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--gl")
            preferGl = true;
    }

    auto resRoot = AssetPaths::resourceRoot(argc > 0 ? argv[0] : "");
    SdlWindow window("SosGpuTests", 800, 600, false, true);
    SdlInput input(window);
    FilamentRendererConfig cfg;
    cfg.nativeWindow = window.nativeWindowHandle();
    cfg.width = window.drawableSize().x;
    cfg.height = window.drawableSize().y;
    cfg.preferOpenGl = preferGl;
    cfg.materialsDir = AssetPaths::pathToUtf8(resRoot / "materials");

    FilamentRenderer renderer(cfg);
    if (!renderer.valid())
        throw std::runtime_error("FilamentRenderer failed to initialize in headless mode");

    struct TestScene : Scene {
        void build() override {}
    } scene;
    scene.lighting.post = PostSettings::stylizedArcade();

    // 1. Standard PBR / Clearcoat cube
    Entity cube = scene.spawn("PbrCube", {-2.0f, 1.0f, 0.0f});
    {
        MeshComponent mc;
        mc.asset = PrimitiveFactory::createCube();
        mc.material = MaterialAsset::carPaint();
        cube.emplace<MeshComponent>(std::move(mc));
    }

    // 2. Stylized Toon sphere (Fall Guys look)
    Entity sphere = scene.spawn("ToonSphere", {2.0f, 1.0f, 0.0f});
    {
        MeshComponent mc;
        mc.asset = PrimitiveFactory::createSphere();
        mc.material = MaterialAsset::toon();
        sphere.emplace<MeshComponent>(std::move(mc));
    }

    // 3. Point Light
    Entity light = scene.spawn("WarmPoint", {0.0f, 3.0f, 2.0f});
    light.emplace<PointLightComponent>(Vec3{1.0f, 0.85f, 0.65f}, 4.0f, 14.0f);

    // 4. Flat Terrain
    Entity terrain = scene.spawn("Terrain", {0.0f, 0.0f, 0.0f});
    {
        TerrainComponent tc;
        tc.asset = TerrainAsset::createFlat(64, 1.0f);
        terrain.emplace<TerrainComponent>(std::move(tc));
    }

    Camera cam;
    cam.position = {0.0f, 4.0f, 9.0f};
    cam.yaw = 0.0;
    cam.pitch = -0.35;
    Projection proj = Projection::perspective(Projection::focalFromFovDegrees(60.0), 0.1, 200.0);

    DebugDraw dbg;
    dbg.line({-4, 0, 0}, {4, 0, 0}, {1, 0, 0}, 0.9f, false);
    dbg.line({0, 0, -4}, {0, 0, 4}, {0, 0, 1}, 0.9f, false);

    FrameSize fs = FrameSize::make({800, 600}, {800, 600}, 1.0f);
    for (int f = 0; f < 30; ++f) {
        (void)input.poll(1.0f / 60.0f, false, false, false);
        HudCanvas canvas;
        canvas.roundedRect(20.f, 20.f, 220.f, 40.f, {0.1f, 0.12f, 0.16f}, 0.9f, 6.f, 1.f,
                           {0.3f, 0.6f, 0.95f}, 0.8f);
        canvas.text(32.f, 34.f, "SOS v2.0 Phase 2", 1.2f, {1.f, 1.f, 1.f}, 1.f);
        bool ok = renderer.renderScene(scene, cam, proj, fs, 1.0f / 60.0f,
                                       ViewportShadingMode::Rendered, &dbg,
                                       [&](filament::View &ov, FilamentHudRenderer &hud) {
                                           hud.draw(ov, canvas, fs);
                                       });
        if (!ok)
            throw std::runtime_error("renderScene failed on swapchain");
    }

    // Off-screen RenderTarget (docked Studio viewport path)
    filament::Texture *lastRt = nullptr;
    for (int f = 0; f < 30; ++f) {
        lastRt = renderer.renderSceneToTexture(scene, cam, proj, 640, 400, 1.0f / 60.0f,
                                               ViewportShadingMode::MaterialPreview, &dbg);
        if (!lastRt)
            throw std::runtime_error("renderSceneToTexture returned null");
    }

    // Pixel-readback regression check:
    //  1. TrueType Roboto text renders visibly on a solid black strip (catches flipUV/atlas bugs).
    //  2. Off-screen RenderTarget composited via externalTexture is right-side up (blue sky on top,
    //     bright red ground box on bottom).
    {
        auto fontPath = resRoot / "assets" / "fonts" / "Roboto-Regular.ttf";
        auto fRes = FontLoader::load(fontPath, 20.f);
        if (!fRes || !fRes.value)
            throw std::runtime_error("Failed to load Roboto-Regular.ttf for GPU readback test");

        TestScene orientScene;
        orientScene.lighting.post.toneMap = ToneMap::Neutral;
        orientScene.lighting.zenithColor = {0.02f, 0.15f, 0.95f};
        orientScene.lighting.horizonColor = {0.05f, 0.20f, 0.90f};
        orientScene.lighting.groundFill = {0.05f, 0.20f, 0.90f};
        Entity redFloor = orientScene.spawn("RedFloor", {0.0f, -1.5f, 0.0f});
        redFloor.transform().scale = {40.0f, 1.0f, 40.0f};
        {
            MeshComponent mc;
            mc.asset = PrimitiveFactory::createCube();
            auto mat = std::make_shared<MaterialAsset>();
            mat->baseColor = {0.95f, 0.02f, 0.02f};
            mat->roughness = 0.95f;
            mat->metallic = 0.0f;
            mc.material = mat;
            redFloor.emplace<MeshComponent>(std::move(mc));
        }
        Camera oCam;
        oCam.position = {0.0f, 1.5f, 8.0f};
        oCam.yaw = 0.0;
        oCam.pitch = 0.0;

        auto *rtTex = renderer.renderSceneToTexture(orientScene, oCam, proj, 400, 300, 1.0f / 60.0f,
                                                    ViewportShadingMode::Rendered, nullptr);
        if (!rtTex)
            throw std::runtime_error("Orientation scene renderSceneToTexture returned null");

        FrameSize curFs = window.frameSize(1.0f);
        const std::uint32_t rw = std::min(curFs.drawable.x, 800u);
        const std::uint32_t rh = std::min(curFs.drawable.y, 600u);
        std::vector<std::uint8_t> pixels(std::size_t(rw) * rh * 4, 0);
        struct ReadState {
            std::vector<std::uint8_t> *dst;
            bool done = false;
        } readState{&pixels, false};

        HudCanvas readCanvas;
        readCanvas.rect(0.f, 0.f, float(curFs.window.x), float(curFs.window.y), {0.f, 0.f, 0.f}, 1.f);
        // Top strip (y = 20..80): bright white Roboto text on pure black background
        readCanvas.text(40.f, 36.f, "SOS ENGINE v2.0 STUDIO 12345 ABCDEFGH", 1.0f, {1.f, 1.f, 1.f},
                        1.f, fRes.value);
        // Viewport box (x = 40, y = 100, w = 400, h = 300): blue sky at top, red floor at bottom
        readCanvas.externalTexture(40.f, 100.f, 400.f, 300.f, 1);

        if (renderer.hud())
            renderer.hud()->bindExternalTexture(1, rtTex);

        bool issued = false;
        for (int f = 0; f < 16 && !readState.done; ++f) {
            (void)input.poll(1.0f / 60.0f, false, false, false);
            renderer.presentOverlay(
                curFs,
                [&](filament::View &ov, FilamentHudRenderer &hud) {
                    hud.draw(ov, readCanvas, curFs);
                },
                [&]() {
                    if (!issued) {
                        issued = true;
                        filament::backend::PixelBufferDescriptor pbd(
                            pixels.data(), pixels.size(),
                            filament::backend::PixelDataFormat::RGBA,
                            filament::backend::PixelDataType::UBYTE,
                            [](void *, size_t, void *u) {
                                static_cast<ReadState *>(u)->done = true;
                            },
                            &readState);
                        renderer.renderer()->readPixels(0, 0, rw, rh, std::move(pbd));
                    }
                });
            if (f == 4)
                renderer.engine()->flushAndWait();
        }
        renderer.engine()->flushAndWait();
        if (!readState.done)
            throw std::runtime_error("GPU readPixels callback did not complete");

        // Count bright text pixels across the text band (check using Filament's bottom-up OR top-down
        // readPixels convention: readPixels places low-address row 0 at the bottom of the framebuffer
        // in OpenGL convention, so locate our reference marker row: y=20..80 is within the first or
        // last 100 rows depending on origin — sample the viewport top vs bottom relative to it!).
        const float cs = float(curFs.contentScale);
        auto countBrightInRows = [&](std::uint32_t y0, std::uint32_t y1) {
            int cnt = 0;
            for (std::uint32_t y = y0; y < std::min(y1, rh); ++y) {
                for (std::uint32_t x = std::uint32_t(30 * cs);
                     x < std::min(rw, std::uint32_t(520 * cs)); ++x) {
                    const auto *px = &pixels[(std::size_t(y) * rw + x) * 4];
                    if (px[0] > 180 && px[1] > 180 && px[2] > 180)
                        ++cnt;
                }
            }
            return cnt;
        };
        const std::uint32_t bandH = std::min(rh, std::uint32_t(90 * cs));
        int brightTopBuf = countBrightInRows(0, bandH);
        int brightBotBuf = countBrightInRows(rh > bandH ? rh - bandH : 0, rh);
        int brightText = std::max(brightTopBuf, brightBotBuf);
        const bool bufIsTopDown = (brightTopBuf >= brightBotBuf);
        std::cout << "SosGpuTests readback (" << renderer.backendName()
                  << "): brightText=" << brightText << " bufTopDown=" << bufIsTopDown << "\n";
        if (brightText < 200) {
            throw std::runtime_error("Roboto text readback failed: only " +
                                     std::to_string(brightText) + " bright pixels rendered");
        }

        // Sample average RGB at visual top of viewport (y=130) vs visual bottom of viewport (y=360)
        auto sampleVisualPatch = [&](float vx, float vy) {
            std::uint32_t pxX = std::clamp(std::uint32_t(vx * cs), 0u, rw - 1);
            std::uint32_t topDownY = std::clamp(std::uint32_t(vy * cs), 0u, rh - 1);
            std::uint32_t pxY = bufIsTopDown ? topDownY : (rh - 1 - topDownY);
            const auto *px = &pixels[(std::size_t(pxY) * rw + pxX) * 4];
            return std::array<int, 3>{px[0], px[1], px[2]};
        };
        auto vpTop = sampleVisualPatch(240.f, 130.f);
        auto vpBot = sampleVisualPatch(240.f, 360.f);
        std::cout << "SosGpuTests viewport RGB: top=(" << vpTop[0] << "," << vpTop[1] << ","
                  << vpTop[2] << ") bot=(" << vpBot[0] << "," << vpBot[1] << "," << vpBot[2]
                  << ")\n";
        if (!(vpBot[0] > vpBot[2] + 60 && vpTop[2] > vpTop[0])) {
            throw std::runtime_error("Offscreen 3D viewport is upside down (expected blue sky at "
                                     "top and red floor at bottom)");
        }
        if (renderer.hud())
            renderer.hud()->clearExternalTextures();
    }

    // Resize swapchain & test all shading modes + GPU pick
    renderer.resizeSwapChain(1024, 640);
    fs = FrameSize::make({1024, 640}, {1024, 640}, 1.0f);
    const ViewportShadingMode modes[] = {ViewportShadingMode::Wireframe, ViewportShadingMode::Solid,
                                         ViewportShadingMode::MaterialPreview,
                                         ViewportShadingMode::Rendered};
    for (int f = 0; f < 30; ++f) {
        if (!renderer.renderScene(scene, cam, proj, fs, 1.0f / 60.0f, modes[f % 4], &dbg))
            throw std::runtime_error("renderScene failed after resize");
    }
    (void)renderer.pickEntity(512, 320);

    const std::string backend = renderer.backendName();
    renderer.shutdown();
    std::cout << "PASS SosGpuTests (90 frames, Filament " << backend
              << ", PBR + Toon + Terrain + IBL + DebugDraw + Offscreen RT + HUD)\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL SosGpuTests: " << e.what() << "\n";
    return 1;
}
