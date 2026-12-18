#include "assets/AssetPaths.hpp"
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
#include <iostream>
#include <stdexcept>

int main(int argc, char **argv) try {
    using namespace sos;

    SdlWindow window("SosGpuTests", 800, 600, false, true);
    SdlInput input(window);
    FilamentRendererConfig cfg;
    cfg.nativeWindow = window.nativeWindowHandle();
    cfg.width = window.drawableSize().x;
    cfg.height = window.drawableSize().y;
    cfg.materialsDir = AssetPaths::pathToUtf8(
        AssetPaths::resourceRoot(argc > 0 ? argv[0] : "") / "materials");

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
        MeshComponent mc{PrimitiveFactory::createCube()};
        mc.material = MaterialAsset::carPaint();
        cube.emplace<MeshComponent>(std::move(mc));
    }

    // 2. Stylized Toon sphere (Fall Guys look)
    Entity sphere = scene.spawn("ToonSphere", {2.0f, 1.0f, 0.0f});
    {
        MeshComponent mc{PrimitiveFactory::createSphere()};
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
    for (int f = 0; f < 30; ++f) {
        auto *tex = renderer.renderSceneToTexture(scene, cam, proj, 640, 400, 1.0f / 60.0f,
                                                  ViewportShadingMode::MaterialPreview, &dbg);
        if (!tex)
            throw std::runtime_error("renderSceneToTexture returned null");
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
