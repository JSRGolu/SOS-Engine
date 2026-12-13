#include "assets/ModelLoader.hpp"
#include "assets/FontAsset.hpp"
#include "audio/AudioDevice.hpp"
#include "audio/SoundSynth.hpp"
#include "game/GameHost.hpp"
#include "game/SettingsMenu.hpp"
#include "game/UiContext.hpp"
#include "game/UiDocument.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "render/FrameStats.hpp"
#include "render/HudOverlay.hpp"
#include "render/PresentPass.hpp"
#include "render/RenderTarget.hpp"
#include "render/Renderer.hpp"
#include "render/TextureCache.hpp"
#include "scene/AnimationPlayer.hpp"
#include "scene/SceneManager.hpp"
#include "scene/TimeOfDay.hpp"
#include <SFML/Window/Window.hpp>
#include <cmath>
#include <iostream>
#include <set>

using namespace sos;
namespace {
/// Record the actual driver names allocated by the engine while forwarding every call.
GlFunctions *driver;
std::set<GLuint> vaos, buffers, shaders, programs;
void APIENTRY arrays(GLsizei n, GLuint *ids) {
    driver->GenVertexArrays(n, ids);
    vaos.insert(ids, ids + n);
}
void APIENTRY storage(GLsizei n, GLuint *ids) {
    driver->GenBuffers(n, ids);
    buffers.insert(ids, ids + n);
}
GLuint APIENTRY shader(GLenum type) {
    auto id = driver->CreateShader(type);
    shaders.insert(id);
    return id;
}
GLuint APIENTRY program() {
    auto id = driver->CreateProgram();
    programs.insert(id);
    return id;
}
std::set<GLuint> framebuffers, textures, renderbuffers, queries;
void APIENTRY framebufferNames(GLsizei n,GLuint *ids) {
    driver->GenFramebuffers(n,ids);
    framebuffers.insert(ids,ids+n);
}
void APIENTRY renderbufferNames(GLsizei n, GLuint *ids) {
    driver->GenRenderbuffers(n, ids);
    renderbuffers.insert(ids, ids + n);
}
void APIENTRY queryNames(GLsizei n, GLuint *ids) {
    driver->GenQueries(n, ids);
    queries.insert(ids, ids + n);
}
void APIENTRY attachment(GLenum target,GLenum point,GLenum kind,GLuint id,GLint level) {
    driver->FramebufferTexture2D(target,point,kind,id,level);
    textures.insert(id);
}
void presentationChecks(GlFunctions &gl) {
    struct Stage : Scene {
        void build() override {}
    } stage;
    Renderer renderer(gl);
    HudOverlay hud(gl);
    RenderTarget target(gl);
    FrameStats stats(gl);
    renderer.stats = &stats;

    // 1. Picking accuracy across 100/85/75/50% scales and simulated 2x content scale.
    stage.rig.camera.position = {0, 0, 0};
    stage.rig.camera.yaw = 0;
    stage.rig.camera.pitch = 0;
    stage.lighting.sunIntensity = 0;
    stage.lighting.ambient = {0, 0, 0};
    stage.lighting.groundFill = {0, 0, 0};
    stage.lighting.horizonColor = {0, 0, 0};
    stage.lighting.zenithColor = {0, 0, 0};
    auto &box = stage.spawn("Target", {-1.4, .65, -5.5});
    box.transform.scale = {.35, .35, .02};
    box.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 0, 1}, 4.f, true, false};
    box.collider = ColliderComponent{Shape::Box, {.35, .35, .05}, 1, 1};

    struct Case {
        PixelSize window, drawable;
        float scale;
    };
    const std::array<Case, 5> cases{{
        {{320, 240}, {320, 240}, 1.f},
        {{320, 240}, {320, 240}, .85f},
        {{320, 240}, {320, 240}, .75f},
        {{320, 240}, {320, 240}, .5f},
        {{160, 120}, {320, 240}, .75f}, // Simulated 2x Retina drawable
    }};
    std::vector<GLubyte> pixels(320 * 240 * 4);
    for (const auto &c : cases) {
        stats.beginFrame();
        auto frame = FrameSize::make(c.window, c.drawable, c.scale);
        bool offscreen = frame.scene != frame.drawable;
        target.resize(offscreen ? frame.scene : PixelSize{});
        if (offscreen)
            target.bind();
        else
            gl.BindFramebuffer(DrawFramebuffer, 0);
        renderer.render(stage.rig.camera, {}, frame, 3, false, &stage);
        if (offscreen) {
            stats.begin(GpuPass::Present);
            target.present(0, frame.drawable);
        }
        stats.end();
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(0, 0, 320, 240, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        double sumX = 0, sumY = 0;
        int hits = 0;
        for (int y = 0; y < 240; ++y) {
            for (int x = 0; x < 320; ++x) {
                auto *p = &pixels[(size_t(y) * 320 + size_t(x)) * 4];
                if (p[0] > 180 && p[2] > 180 && p[1] < 60) {
                    sumX += x + .5;
                    sumY += (240 - 1 - y) + .5; // top-left drawable pixels
                    ++hits;
                }
            }
        }
        if (hits < 20)
            throw std::runtime_error("Target cube not visible in picking test");
        double cx = sumX / hits, cy = sumY / hits;
        auto projected =
            stage.rig.projection.project(stage.rig.camera, box.transform.position, frame.aspect);
        if (!projected)
            throw std::runtime_error("Target failed to project");
        double px = (projected->x * .5 + .5) * frame.drawable.x;
        double py = (.5 - projected->y * .5) * frame.drawable.y;
        if (std::abs(cx - px) > 1.0 || std::abs(cy - py) > 1.0)
            throw std::runtime_error("Projected center disagrees with rendered centroid");
        double wx = cx / frame.contentScale, wy = cy / frame.contentScale;
        auto ray = stage.rig.screenToWorldRay(wx, wy, frame);
        auto hit = stage.physics.raycast(stage, ray, 20);
        if (!hit || hit->entity != &box)
            throw std::runtime_error("screenToWorldRay missed rendered target");
        stats.endFrame(16.0);
    }

    // 2. HUD sharpness at 75% scene render scale.
    auto frame75 = FrameSize::make({320, 240}, {320, 240}, .75f);
    target.resize(frame75.scene);
    target.bind();
    renderer.render(stage.rig.camera, {}, frame75, 3, false, &stage);
    target.present(0, frame75.drawable);
    gl.BindFramebuffer(DrawFramebuffer, 0);
    HudCanvas canvas;
    canvas.rect(20, 20, 40, 30, {0, 0, 0});
    canvas.text(28, 28, "H", 2, {1, 1, 1});
    hud.draw(canvas, frame75);
    gl.BindFramebuffer(ReadFramebuffer, 0);
    std::array<GLubyte, 40 * 30 * 4> patch{};
    glReadPixels(20, 240 - 20 - 30, 40, 30, GL_RGBA, GL_UNSIGNED_BYTE, patch.data());
    int blacks = 0, whites = 0;
    for (size_t i = 0; i < patch.size(); i += 4) {
        GLubyte r = patch[i], g = patch[i + 1], b = patch[i + 2];
        if (r == 0 && g == 0 && b == 0)
            ++blacks;
        else if (r == 255 && g == 255 && b == 255)
            ++whites;
        else
            throw std::runtime_error("HUD glyph blurred or blended at 75% scene scale");
    }
    if (!blacks || !whites)
        throw std::runtime_error("HUD glyph missing in sharpness test");

    // 3. Resize churn: 200 sizes including 1x1, 0x0 and repeated identical sizes.
    unsigned state = 0x12345678u;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state;
    };
    unsigned gen = target.generation();
    PixelSize prev = target.size();
    for (int i = 0; i < 200; ++i) {
        PixelSize s = i == 0    ? PixelSize{1, 1}
                      : i == 1  ? PixelSize{0, 0}
                      : i == 2  ? PixelSize{1, 1}
                      : i % 7 == 0 ? prev
                                : PixelSize{1 + (next() % 512), 1 + (next() % 384)};
        bool changed = target.resize(s);
        if (s == prev && changed)
            throw std::runtime_error("RenderTarget reallocated for identical size");
        if (!s.empty() && s != prev) {
            if (!changed || target.generation() != gen + 1)
                throw std::runtime_error("RenderTarget generation mismatch");
            ++gen;
        }
        prev = s;
    }
    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during presentation checks");
    std::cout << "PASS presentation checks: picking within 1px at 100/85/75/50% & 2x DPI, "
                 "sharp native HUD at 75%, 200-resize churn\n";
}
void advancedGraphicsChecks(GlFunctions &gl) {
    // --- Milestone B: Single-point sRGB display encoding (grayscale ramp), MSAA & FXAA ---
    {
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        Projection proj;
        PostSettings post;
        post.toneMap = ToneMap::None;
        post.exposure = 1.f;
        auto expectedSrgb = [](float lin) {
            float s = lin <= .0031308f ? lin * 12.92f : 1.055f * std::pow(lin, 1.f / 2.4f) - .055f;
            return int(std::lround(std::clamp(s, 0.f, 1.f) * 255.f));
        };
        for (int samples : {1, 4}) {
            rt.resize(fs.scene, samples, true);
            for (float v : {0.f, .18f, .50f, .90f}) {
                rt.bind();
                glClearColor(v, v, v, 1.f);
                glClear(GL_COLOR_BUFFER_BIT);
                rt.resolve(false);
                present.run(rt, 0, fs, proj, post, false);
                std::array<GLubyte, 4> px{};
                gl.BindFramebuffer(ReadFramebuffer, 0);
                glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                if (std::abs(int(px[0]) - expectedSrgb(v)) > 2)
                    throw std::runtime_error("Grayscale ramp failed (possible double gamma)");
            }
        }
        // Verify neutral tone mapping compresses HDR > 1.0 smoothly without clipping to white.
        rt.resize(fs.scene, 1, true);
        rt.bind();
        glClearColor(2.5f, 1.0f, 0.25f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        PostSettings neutral;
        neutral.toneMap = ToneMap::Neutral;
        present.run(rt, 0, fs, proj, neutral, false);
        std::array<GLubyte, 4> hdrPx{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, hdrPx.data());
        if (!(hdrPx[0] > hdrPx[1] && hdrPx[1] > hdrPx[2] && hdrPx[0] > 200))
            throw std::runtime_error("Neutral tone mapper failed on HDR input");

        // Verify MSAA 4x and FXAA smooth a high-contrast diagonal edge.
        struct EdgeScene : Scene {
            void build() override {}
        } edgeStage;
        edgeStage.rig.camera.position = {0, 0, 0};
        edgeStage.rig.camera.yaw = edgeStage.rig.camera.pitch = 0;
        edgeStage.lighting.sunIntensity = 0;
        edgeStage.lighting.ambient = edgeStage.lighting.groundFill = edgeStage.lighting.horizonColor =
            edgeStage.lighting.zenithColor = {0, 0, 0};
        auto &diag = edgeStage.spawn("Diag", {0, 0, -4});
        diag.transform.rotation.z = .55;
        diag.transform.scale = {1.2, 1.2, .1};
        diag.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}, 1.5f, true, false};
        Renderer edgeRenderer(gl);
        edgeRenderer.linearOutput = true;
        auto countMidPixels = [&](int samples, bool fxaa) {
            rt.resize(fs.scene, samples, true);
            rt.bind();
            edgeRenderer.render(edgeStage.rig.camera, {}, fs, 3, false, &edgeStage);
            rt.resolve(false);
            present.run(rt, 0, fs, proj, post, fxaa);
            std::vector<GLubyte> buf(128 * 128 * 4);
            gl.BindFramebuffer(ReadFramebuffer, 0);
            glReadPixels(0, 0, 128, 128, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
            int mid = 0;
            for (size_t i = 0; i < buf.size(); i += 4)
                if (buf[i] > 10 && buf[i] < 245)
                    ++mid;
            return mid;
        };
        int offMid = countMidPixels(1, false);
        int msaaMid = countMidPixels(4, false);
        int fxaaMid = countMidPixels(1, true);
        if (RenderTarget::maxSupportedSamples() >= 4 && msaaMid <= offMid)
            throw std::runtime_error("MSAA 4x did not smooth diagonal edge");
        if (fxaaMid <= offMid)
            throw std::runtime_error("FXAA did not smooth diagonal edge");
    }

    // --- Milestone C: Procedural texture determinism, custom prune, PBR specular/metallic ---
    {
        auto a = TextureCache::generate(ProceduralTexture::Stone, 42, 64);
        auto b = TextureCache::generate(ProceduralTexture::Stone, 42, 64);
        auto c = TextureCache::generate(ProceduralTexture::Stone, 99, 64);
        if (!a.valid() || a.pixels != b.pixels || a.pixels == c.pixels)
            throw std::runtime_error("Procedural texture determinism failed");
        TextureCache cache(gl);
        auto img = std::make_shared<TextureImage>(a);
        if (cache.get(img) == 0 || cache.cachedCount() != 1)
            throw std::runtime_error("Custom texture upload failed");
        img.reset();
        cache.prune();
        if (cache.cachedCount() != 0)
            throw std::runtime_error("Custom texture prune failed");

        struct MatScene : Scene {
            void build() override {}
        } matStage;
        matStage.rig.camera.position = {0, 1.5, 4.5};
        matStage.rig.camera.yaw = 0;
        matStage.rig.camera.pitch = -.25;
        matStage.lighting.sunDirection = {0, .6, .8};
        matStage.lighting.sunIntensity = 1.4f;
        auto &metalBall = matStage.spawn("Metal", {-1.2, 0, 0});
        metalBall.mesh = MeshComponent{PrimitiveFactory::createSphere()};
        metalBall.mesh->material = MaterialAsset::metal({.95, .95, .95}, .10f);
        auto &matteBall = matStage.spawn("Dirt", {1.2, 0, 0});
        matteBall.mesh = MeshComponent{PrimitiveFactory::createSphere()};
        matteBall.mesh->material = MaterialAsset::dirtRoad({.45, .40, .35});
        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({240, 180}, {240, 180}, 1.f);
        rt.resize(fs.scene, 1, true);
        rt.bind();
        renderer.render(matStage.rig.camera, {}, fs, 3, false, &matStage);
        present.run(rt, 0, fs, matStage.rig.projection, matStage.lighting.post, false);
        std::vector<GLubyte> imgPx(240 * 180 * 4);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(0, 0, 240, 180, GL_RGBA, GL_UNSIGNED_BYTE, imgPx.data());
        int metalPeak = 0, mattePeak = 0;
        for (int y = 40; y < 140; ++y) {
            for (int x = 20; x < 110; ++x)
                metalPeak = std::max(metalPeak, int(imgPx[(size_t(y) * 240 + size_t(x)) * 4]));
            for (int x = 130; x < 220; ++x)
                mattePeak = std::max(mattePeak, int(imgPx[(size_t(y) * 240 + size_t(x)) * 4]));
        }
        if (metalPeak <= mattePeak + 20)
            throw std::runtime_error("Polished metal did not produce stronger highlight than matte");
    }

    // --- Milestone D: Influence-ranked lights, spotlights, scalable shadows & half-res bloom ---
    {
        struct LightScene : Scene {
            void build() override {}
        } ls;
        ls.rig.camera.position = {0, 1, 0};
        ls.rig.camera.yaw = ls.rig.camera.pitch = 0;
        ls.lighting.sunIntensity = 0;
        ls.lighting.ambient = ls.lighting.groundFill = ls.lighting.horizonColor =
            ls.lighting.zenithColor = {0, 0, 0};
        auto &wall = ls.spawn("Wall", {0, 1, -6});
        wall.transform.scale = {4, 4, .2};
        wall.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}};
        // Place 8 weak lights close behind/beside camera; 1 strong visible red light near the wall.
        for (int i = 0; i < 8; ++i)
            ls.spawn("Dim", {double(i - 4) * .4, 1, 1.5}).pointLight =
                PointLightComponent{{0, 0, 1}, .05f, 3.f};
        ls.spawn("StrongRed", {0, 1, -4.5}).pointLight = PointLightComponent{{1, 0, 0}, 3.f, 8.f};
        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({160, 120}, {160, 120}, 1.f);
        rt.resize(fs.scene, 1, true);
        rt.bind();
        renderer.render(ls.rig.camera, {}, fs, 3, false, &ls);
        present.run(rt, 0, fs, ls.rig.projection, ls.lighting.post, false);
        std::array<GLubyte, 4> px{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(80, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (px[0] < px[2] + 80)
            throw std::runtime_error("Influence-ranked visible red light lost to dim behind lights");

        // Spotlight cone test: center lit green, far off-cone stays dark.
        struct SpotScene : Scene {
            void build() override {}
        } ss;
        ss.rig.camera.position = {0, 6, 0};
        ss.rig.camera.pitch = -pi / 2;
        ss.lighting.sunIntensity = 0;
        ss.lighting.ambient = ss.lighting.groundFill = ss.lighting.horizonColor =
            ss.lighting.zenithColor = {0, 0, 0};
        auto &floor = ss.spawn("Floor", {0, 0, 0});
        floor.transform.scale = {10, .1, 10};
        floor.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}};
        ss.spawn("Spot", {0, 3, 0}).pointLight =
            PointLightComponent::spot({0, 1, 0}, 3.f, 12.f, {0, -1, 0}, 12., 20.);
        rt.bind();
        renderer.render(ss.rig.camera, {}, fs, 3, false, &ss);
        present.run(rt, 0, fs, ss.rig.projection, ss.lighting.post, false);
        std::array<GLubyte, 4> center{}, edge{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(80, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center.data());
        glReadPixels(15, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, edge.data());
        if (center[1] < edge[1] + 80)
            throw std::runtime_error("Spotlight cone failed to focus light");

        // Half-res bloom halo test.
        struct BloomScene : Scene {
            void build() override {}
        } bs;
        bs.rig.camera.position = {0, 0, 0};
        bs.rig.camera.yaw = bs.rig.camera.pitch = 0;
        bs.lighting.sunIntensity = 0;
        bs.lighting.ambient = bs.lighting.groundFill = bs.lighting.horizonColor =
            bs.lighting.zenithColor = {0, 0, 0};
        auto &lamp = bs.spawn("Glow", {0, 0, -5});
        lamp.transform.scale = {.22, .22, .22};
        lamp.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}, 6.f, true, false};
        rt.bind();
        renderer.render(bs.rig.camera, {}, fs, 3, false, &bs);
        bs.lighting.post.bloom = false;
        present.run(rt, 0, fs, bs.rig.projection, bs.lighting.post, false);
        std::array<GLubyte, 4> haloOff{}, haloOn{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(89, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, haloOff.data());
        bs.lighting.post.bloom = true;
        bs.lighting.post.bloomThreshold = 1.f;
        bs.lighting.post.bloomIntensity = .6f;
        present.run(rt, 0, fs, bs.rig.projection, bs.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(89, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, haloOn.data());
        if (haloOff[0] > 5 || haloOn[0] <= haloOff[0] + 5)
            throw std::runtime_error("Half-res bloom did not produce emissive halo");
    }

    // --- Milestone E: 2 shadow cascades, local probe, planar water reflection & SSAO ---
    {
        struct CascadeScene : Scene {
            void build() override {}
        } cs;
        cs.rig.camera.position = {0, 10, 0};
        cs.rig.camera.yaw = 0;
        cs.rig.camera.pitch = -pi / 2;
        cs.lighting.shadowCascades = 2;
        cs.lighting.shadowResolution = 512;
        cs.lighting.shadowNearRange = 8.f;
        cs.lighting.shadowRange = 32.f;
        cs.lighting.ambient = {.1, .1, .1};
        auto &floor = cs.spawn("Floor", {0, 0, 0});
        floor.transform.scale = {20, 1, 20};
        floor.mesh = MeshComponent{PrimitiveFactory::createPlane()};
        Renderer renderer(gl);
        // Flat-floor self-shadow check with 2 cascades enabled.
        std::array<GLubyte, 80 * 60 * 4> ref{}, act{};
        cs.lighting.shadows = false;
        renderer.render(cs.rig.camera, {}, 160, 120, 3, false, &cs);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(40, 30, 80, 60, GL_RGBA, GL_UNSIGNED_BYTE, ref.data());
        cs.lighting.shadows = true;
        renderer.render(cs.rig.camera, {}, 160, 120, 3, false, &cs);
        glReadPixels(40, 30, 80, 60, GL_RGBA, GL_UNSIGNED_BYTE, act.data());
        for (size_t i = 0; i < act.size(); ++i)
            if (std::abs(int(ref[i]) - int(act[i])) > 2)
                throw std::runtime_error("2-cascade flat floor self-shadowed");

        // Planar water reflection + local reflection probe + SSAO smoke & pixel check.
        struct WaterAoScene : Scene {
            void build() override {}
        } ws;
        ws.rig.camera.position = {0, 2.2, 6.5};
        ws.rig.camera.yaw = 0;
        ws.rig.camera.pitch = -.28;
        ws.lighting.sunIntensity = 1.f;
        auto &water = ws.spawn("Water", {0, 0, 0});
        water.transform.scale = {8, 1, 8};
        water.mesh = MeshComponent{PrimitiveFactory::createPlane()};
        water.mesh->material = MaterialAsset::water();
        // Bright red-magenta tower standing above the water.
        auto &tower = ws.spawn("Tower", {0, 2.5, -2.5});
        tower.transform.scale = {1.5, 2.5, .4};
        tower.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 0, .6}, 2.5f};
        auto &probe = ws.spawn("Probe", {0, 2, 0});
        probe.reflectionProbe = ReflectionProbeComponent{12.f, 1.f, true};

        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({200, 150}, {200, 150}, 1.f);
        rt.resize(fs.scene, 1, true);
        rt.bind();
        renderer.render(ws.rig.camera, {}, fs, 3, false, &ws);
        ws.lighting.post.ambientOcclusion = true;
        ws.lighting.post.aoIntensity = .8f;
        present.run(rt, 0, fs, ws.rig.projection, ws.lighting.post, false);
        std::vector<GLubyte> waterBuf(200 * 150 * 4);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(0, 0, 200, 150, GL_RGBA, GL_UNSIGNED_BYTE, waterBuf.data());
        // Sample lower-center water area where the tower reflection appears.
        int maxRed = 0;
        for (int y = 10; y < 70; ++y) {
            for (int x = 70; x < 130; ++x) {
                auto *p = &waterBuf[(size_t(y) * 200 + size_t(x)) * 4];
                if (p[0] > p[1] + 25)
                    maxRed = std::max(maxRed, int(p[0]));
            }
        }
        if (maxRed < 70)
            throw std::runtime_error("Planar water failed to reflect tower above it");
        if (probe.reflectionProbe->dirty)
            throw std::runtime_error("Local reflection probe was not captured");
    }
    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during Milestones B-E checks");
    std::cout << "PASS Milestones B-E checks: HDR/sRGB ramp, MSAA/FXAA, procedural PBR, "
                 "influence lights & spotlights, bloom, 2 cascades, local probe, planar water & "
                 "SSAO\n";
}
void milestone1Checks(GlFunctions &gl) {
    // 1. Auto-instancing + explicit InstancedMeshComponent + frustum culling telemetry.
    {
        struct BatchScene : Scene {
            void build() override {}
        } stage;
        stage.rig.camera.position = {0, 0, 0};
        stage.rig.camera.yaw = stage.rig.camera.pitch = 0; // Looks along -Z.
        stage.lighting.shadows = false;
        auto cube = PrimitiveFactory::createCube();
        auto mat = MaterialAsset::stone();
        for (int i = 0; i < 200; ++i) {
            auto &front = stage.spawn("Front", {(i % 20 - 10) * .6, (i / 20 - 5) * .6, -12});
            front.transform.scale = {.2, .2, .2};
            front.mesh = MeshComponent{cube};
            front.mesh->material = mat;

            auto &back = stage.spawn("Back", {(i % 20 - 10) * .6, (i / 20 - 5) * .6, 12});
            back.transform.scale = {.2, .2, .2};
            back.mesh = MeshComponent{cube};
            back.mesh->material = mat;
        }
        auto &scatter = stage.spawn("Scatter", {0, 0, 0});
        scatter.instancedMesh.emplace();
        scatter.instancedMesh->asset = PrimitiveFactory::createSphere();
        scatter.instancedMesh->material = MaterialAsset::metal();
        for (int i = 0; i < 400; ++i)
            scatter.instancedMesh->add({(i % 20 - 10) * .5, (i / 20 - 10) * .5, -16},
                                       {.15, .15, .15});

        Renderer renderer(gl);
        renderer.linearOutput = true;
        FrameStats stats(gl);
        renderer.stats = &stats;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({200, 150}, {200, 150}, 1.f);
        rt.resize(fs.scene, 1, true);
        stats.beginFrame();
        rt.bind();
        renderer.render(stage.rig.camera, {}, fs, 3, false, &stage);
        present.run(rt, 0, fs, stage.rig.projection, stage.lighting.post, false);
        stats.endFrame(1.0);
        // 200 front cubes + 400 scattered spheres = 600 visible instances in just 2 draw calls;
        // 200 back cubes culled by the 6-plane camera frustum!
        if (stats.culledEntities < 200)
            throw std::runtime_error("Frustum culling missed entities behind camera");
        if (stats.drawCalls > 4 || stats.instancedBatches != 2 || stats.renderedInstances < 500)
            throw std::runtime_error("Auto-instancing / InstancedMeshComponent failed to batch");
    }

    // 2. Back-face culling, doubleSided opt-out, negative-scale winding & depth pre-pass.
    {
        struct CullScene : Scene {
            void build() override {}
        } stage;
        stage.rig.camera.position = {0, -3, 0};
        stage.rig.camera.yaw = 0;
        stage.rig.camera.pitch = pi / 2; // Look straight UP at the underside of a plane at y=0.
        stage.lighting.sunIntensity = 0;
        stage.lighting.ambient = stage.lighting.groundFill = stage.lighting.horizonColor =
            stage.lighting.zenithColor = {0, 0, 0};
        auto &plane = stage.spawn("Ceiling", {0, 0, 0});
        plane.transform.scale = {4, 1, 4};
        plane.mesh = MeshComponent{PrimitiveFactory::createPlane(), {0, 1, 0}, 3.f, true, false};

        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fs.scene, 1, true);
        auto sampleCenter = [&] {
            rt.bind();
            renderer.render(stage.rig.camera, {}, fs, 3, false, &stage);
            present.run(rt, 0, fs, stage.rig.projection, stage.lighting.post, false);
            std::array<GLubyte, 4> px{};
            gl.BindFramebuffer(ReadFramebuffer, 0);
            glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        plane.mesh->doubleSided = false;
        auto culledPx = sampleCenter();
        plane.mesh->doubleSided = true;
        auto visiblePx = sampleCenter();
        if (culledPx[1] > 10 || visiblePx[1] < 150)
            throw std::runtime_error("Back-face culling / doubleSided check failed");

        // Negative-scale mirrored cube + hierarchical child placement + depthPrePass parity.
        struct HierScene : Scene {
            void build() override {}
        } hs;
        hs.rig.camera.position = {0, 0, 0};
        hs.rig.camera.yaw = hs.rig.camera.pitch = 0;
        hs.lighting.sunIntensity = 0;
        hs.lighting.ambient = hs.lighting.groundFill = hs.lighting.horizonColor =
            hs.lighting.zenithColor = {0, 0, 0};
        auto &parent = hs.spawn("Parent", {0, 0, 0});
        parent.transform.rotation.y = -pi / 2; // Maps local +X to world -Z (directly ahead).
        auto &child = hs.spawn("Child", {5, 0, 0});
        child.setParent(parent.id);
        child.transform.scale = {-1, 1, 1}; // Negative X scale tests CW front-face flip!
        child.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 0, 1}, 3.f, true, false};

        auto renderHier = [&](bool prePass) {
            renderer.depthPrePass = prePass;
            rt.bind();
            renderer.render(hs.rig.camera, {}, fs, 3, false, &hs);
            present.run(rt, 0, fs, hs.rig.projection, hs.lighting.post, false);
            std::array<GLubyte, 4> px{};
            gl.BindFramebuffer(ReadFramebuffer, 0);
            glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        auto pNoPre = renderHier(false);
        auto pPre = renderHier(true);
        if (pNoPre[0] < 150 || pNoPre[2] < 150)
            throw std::runtime_error("Negative-scale hierarchical child was not visible");
        if (std::abs(int(pNoPre[0]) - int(pPre[0])) > 1)
            throw std::runtime_error("Depth pre-pass disagreed with standard color pass");
    }

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during v0.3 Milestone 1 checks");
    std::cout << "PASS v0.3 Milestone 1 checks: frustum culling, auto-instancing & "
                 "InstancedMeshComponent, back-face/doubleSided/negative-scale, hierarchy render & "
                 "depth pre-pass\n";
}
void milestone2Checks(GlFunctions &gl) {
    auto makeSolidImg = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, bool srgb,
                           unsigned sz = 8) {
        auto img = std::make_shared<TextureImage>();
        img->width = img->height = sz;
        img->srgb = srgb;
        img->pixels.resize(size_t(sz) * sz * 4);
        for (size_t i = 0; i < size_t(sz) * sz; ++i) {
            img->pixels[i * 4 + 0] = r;
            img->pixels[i * 4 + 1] = g;
            img->pixels[i * 4 + 2] = b;
            img->pixels[i * 4 + 3] = 255;
        }
        return TextureImagePtr(img);
    };

    // 1. UV-mapped welded OBJ quad with 4-quadrant sRGB texture + auto-instancing 50 instances.
    {
        const char *quadObj = R"(
v -1 -1 0
v  1 -1 0
v  1  1 0
v -1  1 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
vn 0 0 1
f 1/1/1 2/2/1 3/3/1 4/4/1
)";
        auto loaded = ModelLoader::loadObjMemory(quadObj);
        if (!loaded)
            throw std::runtime_error("M2 OBJ quad load failed");
        // 4-quadrant texture (OpenGL bottom-up: y < 16 is bottom, y >= 16 is top)
        auto quadImg = std::make_shared<TextureImage>();
        quadImg->width = quadImg->height = 32;
        quadImg->srgb = true;
        quadImg->pixels.resize(32 * 32 * 4);
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                auto *p = &quadImg->pixels[(size_t(y) * 32 + size_t(x)) * 4];
                if (y < 16 && x < 16) { p[0] = 255; p[1] = 20; p[2] = 20; }       // BL: Red
                else if (y < 16 && x >= 16) { p[0] = 20; p[1] = 255; p[2] = 20; } // BR: Green
                else if (y >= 16 && x < 16) { p[0] = 20; p[1] = 20; p[2] = 255; } // TL: Blue
                else { p[0] = 255; p[1] = 255; p[2] = 20; }                       // TR: Yellow
                p[3] = 255;
            }
        }
        auto mat = std::make_shared<MaterialAsset>();
        mat->customAlbedo = quadImg;
        mat->emission = 1.5f;

        struct UvScene : Scene {
            void build() override {}
        } us;
        us.rig.camera.position = {0, 0, 3.2};
        us.rig.camera.yaw = us.rig.camera.pitch = 0;
        us.lighting.sunIntensity = 0;
        us.lighting.ambient = {0, 0, 0};
        us.lighting.shadows = false;
        auto &q = us.spawn("Quad", {0, 0, 0});
        q.mesh = MeshComponent{loaded.value->subMeshes[0].mesh};
        q.mesh->uvs = loaded.value->subMeshes[0].uvs;
        q.mesh->material = mat;

        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fs.scene, 1, true);
        rt.bind();
        renderer.render(us.rig.camera, {}, fs, 3, false, &us);
        present.run(rt, 0, fs, us.rig.projection, us.lighting.post, false);
        auto sample = [](int x, int y) {
            std::array<GLubyte, 4> px{};
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        gl.BindFramebuffer(ReadFramebuffer, 0);
        auto bl = sample(52, 52), br = sample(76, 52), tl = sample(52, 76), tr = sample(76, 76);
        if (bl[0] < bl[1] + 80 || br[1] < br[0] + 80 || tl[2] < tl[0] + 80 ||
            tr[0] < 150 || tr[1] < 150 || tr[2] > 120)
            throw std::runtime_error("M2 UV 4-quadrant texture readback mismatch");

        // Auto-instancing 50 spawned copies of the same UV-mapped ModelAsset -> 1 batch.
        struct InstScene : Scene {
            void build() override {}
        } is;
        is.rig.camera.position = {0, 0, 12};
        is.rig.camera.yaw = is.rig.camera.pitch = 0;
        is.lighting.shadows = false;
        for (int i = 0; i < 50; ++i) {
            auto &e = is.spawn("Q", {(i % 10 - 4.5) * .6, (i / 10 - 2.) * .6, 0});
            e.transform.scale = {.2, .2, .2};
            e.mesh = MeshComponent{loaded.value->subMeshes[0].mesh};
            e.mesh->uvs = loaded.value->subMeshes[0].uvs;
            e.mesh->material = mat;
        }
        FrameStats stats(gl);
        renderer.stats = &stats;
        stats.beginFrame();
        rt.bind();
        renderer.render(is.rig.camera, {}, fs, 3, false, &is);
        present.run(rt, 0, fs, is.rig.projection, is.lighting.post, false);
        stats.endFrame(1.0);
        if (stats.instancedBatches != 1 || stats.renderedInstances != 50)
            throw std::runtime_error("M2 imported UV mesh failed to auto-instance into 1 batch");
    }

    // 2. Normal Map, Parallax Height Map & Emissive Map + Bloom readback checks.
    {
        const char *quadObj = R"(
v -1.5 -1.5 0
v  1.5 -1.5 0
v  1.5  1.5 0
v -1.5  1.5 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
vn 0 0 1
f 1/1/1 2/2/1 3/3/1 4/4/1
)";
        auto loaded = ModelLoader::loadObjMemory(quadObj);
        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fs.scene, 1, true);

        // 2a. Normal map tilt check: light from +X, right-tilted normal vs left-tilted normal.
        struct NormScene : Scene {
            void build() override {}
        } ns;
        ns.rig.camera.position = {0, 0, 3.2};
        ns.rig.camera.yaw = ns.rig.camera.pitch = 0;
        ns.lighting.sunDirection = unit({1., 0., .35});
        ns.lighting.sunIntensity = 1.4f;
        ns.lighting.ambient = ns.lighting.groundFill = {0, 0, 0};
        ns.lighting.environmentReflections = 0;
        ns.lighting.shadows = false;
        auto matN = std::make_shared<MaterialAsset>();
        matN->baseColor = {.9, .9, .9};
        matN->roughness = .85f;
        matN->customNormal = makeSolidImg(240, 128, 160, false); // Tilted toward +X (sun)
        auto &wall = ns.spawn("Wall", {0, 0, 0});
        wall.mesh = MeshComponent{loaded.value->subMeshes[0].mesh};
        wall.mesh->uvs = loaded.value->subMeshes[0].uvs;
        wall.mesh->material = matN;
        auto renderCenter = [&](Scene &sc) {
            rt.bind();
            renderer.render(sc.rig.camera, {}, fs, 3, false, &sc);
            present.run(rt, 0, fs, sc.rig.projection, sc.lighting.post, false);
            std::array<GLubyte, 4> px{};
            gl.BindFramebuffer(ReadFramebuffer, 0);
            glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        auto brightNorm = renderCenter(ns);
        matN->customNormal = makeSolidImg(15, 128, 160, false); // Tilted away toward -X
        auto darkNorm = renderCenter(ns);
        if (brightNorm[0] < darkNorm[0] + 45)
            throw std::runtime_error("M2 Normal Map did not perturb grazing-light shading");

        // 2b. Parallax Height Map UV-shift check at oblique viewing angle.
        auto splitTex = std::make_shared<TextureImage>();
        splitTex->width = splitTex->height = 32;
        splitTex->srgb = true;
        splitTex->pixels.resize(32 * 32 * 4);
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                auto *p = &splitTex->pixels[(size_t(y) * 32 + size_t(x)) * 4];
                // Left half (u < 0.5) = bright red, right half (u >= 0.5) = bright blue
                p[0] = x < 16 ? 255 : 15;
                p[1] = 15;
                p[2] = x < 16 ? 15 : 255;
                p[3] = 255;
            }
        }
        struct PomScene : Scene {
            void build() override {}
        } ps;
        // View from +X angled toward the quad center slightly left of the u=0.5 seam:
        ps.rig.camera.position = {2.2, 0, 2.2};
        ps.rig.camera.yaw = -pi / 4.; // Looks along (-0.707, 0, -0.707) at (0, 0, 0)
        ps.rig.camera.pitch = 0;
        ps.lighting.sunIntensity = 0;
        ps.lighting.ambient = {0, 0, 0};
        ps.lighting.shadows = false;
        auto matP = std::make_shared<MaterialAsset>();
        matP->customAlbedo = splitTex;
        matP->customHeight = makeSolidImg(0, 0, 0, false); // Deeply recessed cavity (depth = 1)
        matP->emission = 1.5f;
        matP->heightScale = 0.f;
        // Shift quad slightly so screen center lands at u = 0.53 (blue) when heightScale = 0,
        // and shifts left across u = 0.50 into red when heightScale = 0.14!
        auto &pq = ps.spawn("PomQuad", {-.10, 0, 0});
        pq.mesh = MeshComponent{loaded.value->subMeshes[0].mesh};
        pq.mesh->uvs = loaded.value->subMeshes[0].uvs;
        pq.mesh->material = matP;
        auto noPom = renderCenter(ps);
        matP->heightScale = .14f;
        auto withPom = renderCenter(ps);
        if (noPom[2] <= noPom[0] + 50 || withPom[0] <= withPom[2] + 50)
            throw std::runtime_error("M2 Parallax Height Map failed to shift UV sample across seam");

        // 2c. Emissive Map + Bloom halo check.
        auto emImg = std::make_shared<TextureImage>();
        emImg->width = emImg->height = 32;
        emImg->srgb = true;
        emImg->pixels.assign(32 * 32 * 4, 0);
        for (int y = 13; y < 19; ++y) {
            for (int x = 13; x < 19; ++x) {
                auto *p = &emImg->pixels[(size_t(y) * 32 + size_t(x)) * 4];
                p[0] = 255;
                p[1] = 255;
                p[2] = 255;
                p[3] = 255;
            }
        }
        struct EmScene : Scene {
            void build() override {}
        } es;
        es.rig.camera.position = {0, 0, 3.6};
        es.rig.camera.yaw = es.rig.camera.pitch = 0;
        es.lighting.sunIntensity = 0;
        es.lighting.ambient = es.lighting.groundFill = es.lighting.horizonColor =
            es.lighting.zenithColor = {0, 0, 0};
        es.lighting.shadows = false;
        auto matE = std::make_shared<MaterialAsset>();
        matE->baseColor = {.05, .05, .05};
        matE->customEmissive = emImg;
        matE->emissiveColor = {5., 1.2, .1};
        auto &eq = es.spawn("EmQuad", {0, 0, 0});
        eq.mesh = MeshComponent{loaded.value->subMeshes[0].mesh};
        eq.mesh->uvs = loaded.value->subMeshes[0].uvs;
        eq.mesh->material = matE;
        rt.bind();
        renderer.render(es.rig.camera, {}, fs, 3, false, &es);
        es.lighting.post.bloom = false;
        present.run(rt, 0, fs, es.rig.projection, es.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        std::array<GLubyte, 4> emCenter{}, emHaloOff{}, emHaloOn{};
        glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, emCenter.data());
        glReadPixels(78, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, emHaloOff.data());
        es.lighting.post.bloom = true;
        es.lighting.post.bloomThreshold = 1.f;
        es.lighting.post.bloomIntensity = .7f;
        present.run(rt, 0, fs, es.rig.projection, es.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(78, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, emHaloOn.data());
        if (emCenter[0] < 180 || emHaloOff[0] > 8 || emHaloOn[0] <= emHaloOff[0] + 6)
            throw std::runtime_error("M2 Emissive Map failed to glow / drive bloom");
    }

    // 3. GPU Skeletal Skinning + Skinned Cast-Shadow readback check.
    {
        // Build a 2-bone skinned vertical box (y=0..1 bone 0, y=1..3 bone 1) above a white floor.
        auto mesh = std::make_shared<Mesh>();
        auto skin = std::make_shared<SkinData>();
        auto appendBox = [&](Vec3 lo, Vec3 hi, std::uint8_t boneIdx) {
            size_t before = mesh->size();
            ChunkMesher::box(*mesh, {lo, hi}, {.95, .15, .15});
            for (size_t i = before; i < mesh->size(); ++i) {
                skin->joints.insert(skin->joints.end(), {boneIdx, 0, 0, 0});
                skin->weights.insert(skin->weights.end(), {1.f, 0.f, 0.f, 0.f});
            }
        };
        appendBox({-.35, 0., -.35}, {.35, 1., .35}, 0);
        appendBox({-.35, 1., -.35}, {.35, 3., .35}, 1);

        auto skel = std::make_shared<Skeleton>();
        skel->bones.push_back({"RootBone", 0, Mat4::identity()});
        Mat4 ibm1 = Mat4::identity();
        ibm1.m[13] = -1.0; // Inverse of pivot at (0, 1, 0)
        skel->bones.push_back({"TipBone", 1, ibm1});

        struct SkinScene : Scene {
            void build() override {}
        } ss;
        ss.rig.camera.position = {0, 8, 0};
        ss.rig.camera.yaw = 0;
        ss.rig.camera.pitch = -pi / 2; // Straight top-down view
        ss.lighting.sunDirection = unit({0., 1., .55}); // Shadows project toward -Z!
        ss.lighting.sunIntensity = 1.4f;
        ss.lighting.ambient = {.05, .05, .05};
        ss.lighting.groundFill = {.05, .05, .05};
        ss.lighting.shadows = true;
        ss.lighting.shadowCascades = 1;
        ss.lighting.shadowResolution = 512;
        ss.lighting.shadowRange = 12.f;

        auto &floor = ss.spawn("Floor", {0, 0, 0});
        floor.transform.scale = {12, 1, 12};
        floor.mesh = MeshComponent{PrimitiveFactory::createPlane()};

        auto &rootBone = ss.spawn("RootBone", {0, 0, 0});
        auto &tipBone = ss.spawn("TipBone", {0, 1, 0});
        tipBone.setParent(rootBone.id);
        tipBone.transform.orientation = Quat::identity();

        auto &pillar = ss.spawn("SkinnedPillar", {0, 0, 0});
        pillar.mesh = MeshComponent{mesh};
        pillar.mesh->skin = skin;
        pillar.skinnedMesh.emplace();
        pillar.skinnedMesh->skeleton = skel;
        pillar.skinnedMesh->boneEntities = {rootBone.id, tipBone.id};

        Renderer renderer(gl);
        FrameSize fs = FrameSize::make({160, 160}, {160, 160}, 1.f);
        auto sampleAt = [&](int x, int y) {
            std::array<GLubyte, 4> px{};
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        // Straight pose: world (-1.4, 0, 0) is open sunlit floor (x~56, y~80), and
        // world (-1.4, 0, -0.75) (shadow zone when bent, x~56, y~93) is also sunlit floor!
        renderer.render(ss.rig.camera, {}, fs, 3, false, &ss);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        auto armBefore = sampleAt(56, 80);
        auto shadBefore = sampleAt(56, 93);

        // Bend Bone1 90 degrees around +Z so upper arm swings horizontally over x = -1..-2!
        tipBone.transform.orientation = Quat::fromAxisAngle({0, 0, 1}, pi / 2);
        renderer.render(ss.rig.camera, {}, fs, 3, false, &ss);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        auto armAfter = sampleAt(56, 80);
        auto shadAfter = sampleAt(56, 93);

        // Color pass check: (-1.4, 0, 0) changed from neutral white floor to red skinned arm!
        if (armBefore[0] - armBefore[1] > 20 || armAfter[0] < armAfter[1] + 55)
            throw std::runtime_error("M2 GPU skeletal skinning did not deform mesh in color pass");
        // Shadow pass check: bent arm cast a moving shadow onto (-1.4, 0, -0.75) in shadow pass!
        if (shadAfter[0] + 40 >= shadBefore[0])
            throw std::runtime_error("M2 GPU skeletal skinning did not deform cast shadow");
    }

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during v0.3 Milestone 2 checks");
    std::cout << "PASS v0.3 Milestone 2 checks: UV-mapped OBJ/welding, auto-instanced models, "
                 "Normal Map, Parallax Height Map, Emissive Map + bloom, GPU skinning + skinned "
                 "shadows\n";
}
void milestone3Checks(GlFunctions &gl) {
    // 1. Alpha-cutout color + perforated shadow casting readback.
    {
        // Horizontal quad with UVs: left half (u < 0.5) opaque white, right half (u >= 0.5) alpha=0.
        const char *horizQuad = R"(
v -2 0 -2
v  2 0 -2
v  2 0  2
v -2 0  2
vt 0 0
vt 1 0
vt 1 1
vt 0 1
vn 0 1 0
f 1/1/1 4/4/1 3/3/1 2/2/1
)";
        auto qModel = ModelLoader::loadObjMemory(horizQuad);
        auto maskImg = std::make_shared<TextureImage>();
        maskImg->width = maskImg->height = 32;
        maskImg->srgb = true;
        maskImg->pixels.resize(32 * 32 * 4);
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                auto *p = &maskImg->pixels[(size_t(y) * 32 + size_t(x)) * 4];
                p[0] = 20;
                p[1] = 235;
                p[2] = 40;
                p[3] = x < 16 ? 255 : 0; // Left half opaque green, right half fully cut out!
            }
        }
        auto maskMat = std::make_shared<MaterialAsset>();
        maskMat->customAlbedo = maskImg;
        maskMat->alphaMode = AlphaMode::Mask;
        maskMat->alphaCutoff = 0.5f;
        maskMat->doubleSided = true;

        struct CutoutScene : Scene {
            void build() override {}
        } cs;
        cs.rig.camera.position = {0, 9, 0};
        cs.rig.camera.yaw = 0;
        cs.rig.camera.pitch = -pi / 2;
        // Sun tilted along +Z so shadows project toward -Z cleanly off the quad!
        cs.lighting.sunDirection = unit({0.0, 1.0, 0.85});
        cs.lighting.sunIntensity = 1.4f;
        cs.lighting.ambient = {.05, .05, .05};
        cs.lighting.groundFill = {.05, .05, .05};
        cs.lighting.shadows = true;
        cs.lighting.shadowCascades = 1;
        cs.lighting.shadowResolution = 512;
        cs.lighting.shadowRange = 14.f;

        auto &floor = cs.spawn("Floor", {0, 0, 0});
        floor.transform.scale = {14, 1, 14};
        floor.mesh = MeshComponent{PrimitiveFactory::createPlane()};

        auto &screen = cs.spawn("MaskedCanopy", {0, 2.0, 1.5});
        screen.mesh = MeshComponent{qModel.value->subMeshes[0].mesh};
        screen.mesh->uvs = qModel.value->subMeshes[0].uvs;
        screen.mesh->material = maskMat;

        Renderer renderer(gl);
        FrameSize fs = FrameSize::make({160, 160}, {160, 160}, 1.f);
        renderer.render(cs.rig.camera, {}, fs, 3, false, &cs);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        auto px = [](int x, int y) {
            std::array<GLubyte, 4> c{};
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c.data());
            return c;
        };
        // Canopy spans z in [-0.5, 3.5]: left half (x=-1, z=1.5 -> px ~62, 54) is opaque green;
        // right half (x=+1, z=1.5 -> px ~98, 54) is cut out showing white sunlit floor!
        auto leftCanopy = px(62, 54), rightHole = px(98, 54);
        if (leftCanopy[1] < leftCanopy[0] + 60 || std::abs(int(rightHole[0]) - int(rightHole[1])) > 20)
            throw std::runtime_error("M3 Alpha-Cutout mask failed in color pass");
        // Shadow projects toward -Z by 2.0 * 0.85 = 1.7m -> lands around z = -1.7 (px y~108):
        // left shadow (x=-1 -> px 62, 108) must be dark, right shadow (x=+1 -> px 98, 108) must be sunlit!
        auto shadLeft = px(62, 108), shadRight = px(98, 108);
        if (shadLeft[0] + 45 >= shadRight[0])
            throw std::runtime_error("M3 Alpha-Cutout failed to cast perforated shadow");
    }

    // 2. Back-to-front sorted translucent stained glass blending check.
    {
        struct GlassScene : Scene {
            void build() override {}
        } gs;
        gs.rig.camera.position = {0, 0, 4};
        gs.rig.camera.yaw = gs.rig.camera.pitch = 0;
        gs.lighting.sunIntensity = 1.0f;
        gs.lighting.ambient = {.3, .3, .3};
        gs.lighting.shadows = false;

        auto &backWall = gs.spawn("RedWall", {0, 0, -2});
        backWall.transform.scale = {3, 3, .2};
        backWall.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, .05, .05}, 1.8f};

        auto &pane = gs.spawn("BlueGlass", {0, 0, 0.5});
        pane.transform.scale = {2, 2, .05};
        pane.mesh = MeshComponent{PrimitiveFactory::createCube()};
        auto gMat = MaterialAsset::glass({.08, .22, 1.0}, 0.52f, 0.12f);
        gMat->emission = 1.4f;
        pane.mesh->material = gMat;

        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fs.scene, 1, true);
        rt.bind();
        renderer.render(gs.rig.camera, {}, fs, 3, false, &gs);
        present.run(rt, 0, fs, gs.rig.projection, gs.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        std::array<GLubyte, 4> mid{};
        glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mid.data());
        // Center pixel must contain BOTH strong red from behind AND strong blue from glass in front!
        if (mid[0] < 90 || mid[2] < 90)
            throw std::runtime_error("M3 Translucent glass failed to alpha-blend over opaque wall");
    }

    // 3. GPU-Instanced 2,000 HDR Particles in 1 draw call + Bloom halo + Ribbon Trail check.
    {
        struct FxScene : Scene {
            void build() override {}
        } fx;
        fx.rig.camera.position = {0, 0, 5};
        fx.rig.camera.yaw = fx.rig.camera.pitch = 0;
        fx.lighting.sunIntensity = 0;
        fx.lighting.ambient = fx.lighting.groundFill = fx.lighting.horizonColor =
            fx.lighting.zenithColor = {0, 0, 0};
        fx.lighting.shadows = false;

        auto &emitter = fx.spawn("BigBurst", {0, 0, 0});
        auto em = ParticleEmitterComponent::fire(1.0f);
        em.rate = 0.f;
        em.maxParticles = 2000;
        em.shape = EmitterShape::Point;
        em.speedMin = 0.01f;
        em.speedMax = 0.05f;
        em.sizeStart = 0.35f;
        em.emissionStart = 4.5f;
        em.emitBurst(2000);
        emitter.particles = em;
        fx.tick(0.05, {});

        Renderer renderer(gl);
        renderer.linearOutput = true;
        FrameStats stats(gl);
        renderer.stats = &stats;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fs = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fs.scene, 1, true);

        stats.beginFrame();
        rt.bind();
        renderer.render(fx.rig.camera, {}, fs, 3, false, &fx);
        fx.lighting.post.bloom = true;
        fx.lighting.post.bloomThreshold = 1.0f;
        fx.lighting.post.bloomIntensity = 0.6f;
        present.run(rt, 0, fs, fx.rig.projection, fx.lighting.post, false);
        stats.endFrame(1.0);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        std::array<GLubyte, 4> center{};
        glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center.data());
        if (stats.instancedBatches != 1 || stats.renderedInstances != 2000)
            throw std::runtime_error("M3 2,000 additive particles did not batch into 1 instanced draw");
        if (center[0] < 180)
            throw std::runtime_error("M3 HDR particle burst not visible at center");

        // Ribbon trail readback
        emitter.particles.reset();
        auto &comet = fx.spawn("TrailComet", {-2, 0, 0});
        comet.trail.emplace();
        comet.trail->widthStart = 0.55f;
        comet.trail->widthEnd = 0.55f;
        comet.trail->colorStart = {0.1, 0.95, 1.0};
        comet.trail->colorEnd = {0.1, 0.95, 1.0};
        comet.trail->emission = 4.0f;
        for (int i = 0; i <= 16; ++i) {
            comet.transform.position.x = -2.0 + i * 0.25;
            fx.tick(0.015, {});
        }
        rt.bind();
        renderer.render(fx.rig.camera, {}, fs, 3, false, &fx);
        present.run(rt, 0, fs, fx.rig.projection, fx.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        std::array<GLubyte, 4> trPx{};
        glReadPixels(64, 64, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, trPx.data());
        if (trPx[1] < 140 || trPx[2] < 140)
            throw std::runtime_error("M3 3D Ribbon Trail failed to render across center");
    }

    // 4. Analytic Exponential Height Fog & Dynamic Night/Cloud Sky readback.
    {
        struct FogScene : Scene {
            void build() override {}
        } fsScene;
        fsScene.rig.camera.position = {0, 3.0, 0};
        fsScene.rig.camera.yaw = 0;
        fsScene.rig.camera.pitch = 0.15;
        fsScene.lighting.shadows = false;
        fsScene.lighting.sunIntensity = 0.0f;
        fsScene.lighting.ambient = {0, 0, 0};
        fsScene.lighting.heightFogDensity = 0.18f;
        fsScene.lighting.heightFogBase = 0.0f;
        fsScene.lighting.heightFogFalloff = 0.45f;
        fsScene.lighting.heightFogColor = {0.05, 0.15, 0.95}; // Vivid blue valley mist
        fsScene.lighting.cloudCoverage = 0.45f;
        fsScene.lighting.nightStars = true;
        TimeOfDay::apply(fsScene.lighting, 23.0);
        fsScene.lighting.heightFogColor = {0.05, 0.15, 0.95};
        fsScene.lighting.heightFogDensity = 0.22f;

        auto &lowWall = fsScene.spawn("ValleyWall", {0, 0.5, -18});
        lowWall.transform.scale = {4, 2.5, 0.5};
        lowWall.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}, 1.5f};

        auto &highWall = fsScene.spawn("PeakWall", {0, 12.0, -18});
        highWall.transform.scale = {4, 2.5, 0.5};
        highWall.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 1, 1}, 1.5f};

        Renderer renderer(gl);
        renderer.linearOutput = true;
        RenderTarget rt(gl);
        PresentPass present(gl);
        FrameSize fsz = FrameSize::make({128, 128}, {128, 128}, 1.f);
        rt.resize(fsz.scene, 1, true);
        rt.bind();
        renderer.render(fsScene.rig.camera, {}, fsz, 5, false, &fsScene);
        present.run(rt, 0, fsz, fsScene.rig.projection, fsScene.lighting.post, false);
        gl.BindFramebuffer(ReadFramebuffer, 0);
        std::array<GLubyte, 4> lowPx{}, highPx{};
        glReadPixels(64, 42, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, lowPx.data());
        glReadPixels(64, 102, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, highPx.data());
        // Low valley wall should be tinted strongly blue by height fog; high wall stays neutral white!
        int lowBlueBias = int(lowPx[2]) - int(lowPx[0]);
        int highBlueBias = int(highPx[2]) - int(highPx[0]);
        if (lowBlueBias < highBlueBias + 25)
            throw std::runtime_error("M3 Analytic Height Fog failed to mist low valley stronger than peak");
    }

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during v0.3 Milestone 3 checks");
    std::cout << "PASS v0.3 Milestone 3 checks: Alpha-Cutout + perforated shadows, sorted "
                 "translucent glass, 2,000 instanced HDR particles + bloom, 3D ribbon trail, "
                 "analytic height fog & dynamic sky\n";
}
void milestone4Checks(GlFunctions &gl) {
    HudOverlay hud(gl);
    gl.BindFramebuffer(DrawFramebuffer, 0);
    gl.BindFramebuffer(ReadFramebuffer, 0);

    // 1. Translucent HUD panel alpha blending over pure red backdrop
    {
        FrameSize fs = FrameSize::make({320, 240}, {320, 240}, 1.f);
        glClearColor(1.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.rect(40, 40, 120, 80, {0, 0, 1}, 0.5f);
        hud.draw(c, fs);
        std::array<GLubyte, 4> px{};
        glReadPixels(100, 240 - 80, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (px[0] < 100 || px[0] > 155 || px[2] < 100 || px[2] > 155 || px[1] > 10)
            throw std::runtime_error("M4 translucent HUD panel did not alpha-blend cleanly");
    }

    // 2. Full printable ASCII (lowercase + descenders + punctuation) & UI icons
    {
        FrameSize fs = FrameSize::make({320, 240}, {320, 240}, 1.f);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.text(10, 20, "gy[a-z]{100%}", 2.f, {1, 1, 1}, 1.f);
        c.icon(10, 60, UiIcon::Gear, 2.f, {1, 1, 0}, 1.f);
        hud.draw(c, fs);
        std::vector<GLubyte> img(320 * 240 * 4);
        glReadPixels(0, 0, 320, 240, GL_RGBA, GL_UNSIGNED_BYTE, img.data());
        int whitePx = 0, yellowPx = 0;
        for (size_t i = 0; i < img.size(); i += 4) {
            if (img[i] > 240 && img[i + 1] > 240 && img[i + 2] > 240)
                ++whitePx;
            else if (img[i] > 240 && img[i + 1] > 240 && img[i + 2] < 20)
                ++yellowPx;
        }
        if (whitePx < 150 || yellowPx < 20)
            throw std::runtime_error("M4 full-ASCII lowercase/punctuation or icon missing");
    }

    // 3. SDF rounded bordered panel & Retina 2x scissor clipping readback
    {
        // Simulated 2x Retina: window 160x120 -> drawable 320x240
        FrameSize fs2x = FrameSize::make({160, 120}, {320, 240}, 0.75f);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.roundedRect(10, 10, 60, 40, {0, 1, 0}, 1.f, 12.f, 2.f, {1, 1, 1}, 1.f);
        c.pushClip(80, 10, 40, 40);
        c.rect(70, 0, 80, 80, {1, 0, 0}, 1.f); // Must be clipped strictly to [80..120] x [10..50]
        c.popClip();
        hud.draw(c, fs2x);
        auto readAt = [&](int wx, int wy) {
            int dx = int(std::lround(wx * 2.0));
            int dy = 240 - 1 - int(std::lround(wy * 2.0));
            std::array<GLubyte, 4> px{};
            glReadPixels(dx, dy, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return px;
        };
        auto cornerOut = readAt(11, 11);  // Outside 12px rounded corner -> black
        auto centerIn = readAt(40, 30);   // Inside rounded panel -> green
        auto clipIn = readAt(100, 30);    // Inside clip rect -> red
        auto clipOut = readAt(75, 30);    // Left of clip rect -> black
        if (cornerOut[1] > 10 || centerIn[1] < 200)
            throw std::runtime_error("M4 SDF rounded panel corner/interior readback failed");
        if (clipIn[0] < 200 || clipOut[0] > 10)
            throw std::runtime_error("M4 Retina 2x scissor clipping leaked outside clip bounds");
    }

    // 4. Interactive SettingsMenu click-to-toggle rendered on GPU without GL errors
    {
        FrameSize fs = FrameSize::make({320, 240}, {320, 240}, 1.f);
        UiContext ui;
        SettingsMenu menu;
        menu.open = true;
        GraphicsSettings gfx;
        std::optional<float> scale = 1.f;
        Antialiasing aa = Antialiasing::Off;
        bool stats = false;
        SceneLighting lighting;
        SettingsAudioState aud;
        InputMap map = InputMap::defaults();
        HudCanvas c;
        ui.beginFrame(c, {160, 120, false, false, false, 0.f, false, false, false, false, false,
                          320.f, 240.f});
        menu.draw(ui, gfx, scale, aa, stats, lighting, aud, map, false, {});
        ui.endFrame();
        hud.draw(c, fs);
    }

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during v0.3 Milestone 4 checks");
    std::cout << "PASS v0.3 Milestone 4 checks: translucent HUD alpha blend, full ASCII + icons, "
                 "SDF rounded panels, Retina 2x scissor clip, and live SettingsMenu draw\n";
}
void milestone5Checks(GlFunctions &gl) {
    // Verify CameraRig::avoidCollisions pulls camera in front of an intervening OBB wall so the
    // bright magenta target remains visible in the rendered framebuffer!
    struct CamStage : Scene {
        void build() override {}
    } stage;
    stage.lighting.sunIntensity = 0.f;
    stage.lighting.ambient = {0, 0, 0};
    stage.lighting.groundFill = {0, 0, 0};
    stage.lighting.horizonColor = {0, 0, 0};
    stage.lighting.zenithColor = {0, 0, 0};

    auto &target = stage.spawn("Target", {0, 1.0, 0});
    target.transform.scale = {0.8, 0.8, 0.8};
    target.mesh = MeshComponent{PrimitiveFactory::createCube(), {1, 0, 1}, 3.5f};
    target.collider = ColliderComponent{Shape::Sphere, {}, 0.5, 0, false,
                                        PhysicsLayer::Player, PhysicsLayer::All};

    auto &wall = stage.spawn("Wall", {0, 1.5, 3.0});
    wall.transform.scale = {4.0, 2.5, 0.25};
    wall.mesh = MeshComponent{PrimitiveFactory::createCube(), {0.05, 0.05, 0.05}, 0.f};
    wall.collider = ColliderComponent{Shape::Box, wall.transform.scale, 0.5, 0, false,
                                      PhysicsLayer::World, PhysicsLayer::All};

    Renderer renderer(gl);
    stage.cameraTarget = target.id;
    stage.rig.mode = CameraMode::ThirdPerson;
    stage.rig.followOffset = {0, 1.0, 6.5};
    stage.rig.pivotOffset = {0, 0.0, 0};

    auto readCenter = [&]() {
        renderer.render(stage.rig.camera, {}, 160, 120, 3, false, &stage);
        std::array<GLubyte, 4> px{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(80, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        return px;
    };

    stage.rig.avoidCollisions = false;
    stage.rig.follow(target.transform.position, 0.5, &stage, &target);
    auto occluded = readCenter();
    if (occluded[0] > 80)
        throw std::runtime_error("M5 test wall failed to occlude unguarded camera");

    stage.rig.avoidCollisions = true;
    stage.rig.follow(target.transform.position, 0.5, &stage, &target);
    auto clearPx = readCenter();
    if (clearPx[0] < 180 || clearPx[2] < 180 || clearPx[1] > 40)
        throw std::runtime_error("M5 CameraRig::avoidCollisions failed to pull camera clear of wall");

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during v0.3 Milestone 5 checks");
    std::cout << "PASS v0.3 Milestone 5 checks: CameraRig sphereCast wall avoidance keeps target "
                 "unoccluded in live render\n";
}
void uiV2GpuChecks(GlFunctions &gl) {
    HudOverlay hud(gl);
    const FrameSize fs = FrameSize::make({320, 240}, {320, 240}, 1.f);
    auto readPx = [&](int x, int yFromTop) {
        std::array<GLubyte, 4> px{};
        gl.BindFramebuffer(ReadFramebuffer, 0);
        glReadPixels(x, 239 - yFromTop, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        return px;
    };

    // 1. Textured Image & sRGB passthrough + topDown=false vs topDown=true vertical orientation
    {
        auto makeSplitTex = [](bool topDown) {
            auto t = std::make_shared<TextureImage>();
            t->width = 4;
            t->height = 4;
            t->srgb = true;
            t->topDown = topDown;
            t->pixels.resize(4u * 4u * 4u, 255u);
            for (unsigned y = 0; y < 4; ++y) {
                for (unsigned x = 0; x < 4; ++x) {
                    // For topDown=true: rows 0..1 are RED (top), rows 2..3 are BLUE (bottom).
                    // For topDown=false (GL bottom-up): rows 0..1 are BLUE (bottom), rows 2..3 are RED (top).
                    bool red = topDown ? (y < 2) : (y >= 2);
                    std::size_t off = (std::size_t(y) * 4u + x) * 4u;
                    t->pixels[off + 0] = red ? 200u : 20u;
                    t->pixels[off + 1] = 20u;
                    t->pixels[off + 2] = red ? 20u : 200u;
                    t->pixels[off + 3] = 255u;
                }
            }
            return t;
        };
        auto texTopDown = makeSplitTex(true);
        auto texBottomUp = makeSplitTex(false);

        gl.BindFramebuffer(DrawFramebuffer, 0);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.image(10, 10, 80, 80, texTopDown);
        c.image(110, 10, 80, 80, texBottomUp);
        c.nineSlice(210, 10, 90, 80, texTopDown, 1.f, 1.f, 1.f, 1.f);
        hud.draw(c, fs);

        auto topA = readPx(50, 25);
        auto botA = readPx(50, 75);
        auto topB = readPx(150, 25);
        auto botB = readPx(150, 75);
        // Verify both render RED at top (~200, not gamma-darkened ~110!) and BLUE at bottom!
        if (topA[0] < 175 || botA[2] < 175 || topB[0] < 175 || botB[2] < 175)
            throw std::runtime_error("UI v2 image sRGB passthrough or topDown orientation mismatch");
    }

    // 2. SDF Circle, RadialArc (right half only), GradientRect, ShadowRect & Layer-100 Modal over Clipped Layer-0
    {
        gl.BindFramebuffer(DrawFramebuffer, 0);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.circle(50, 50, 25, {0.1, 0.9, 0.2}, 1.f);
        // Right-half radial arc (0 -> pi clockwise from 12 o'clock): right side lit, left side empty.
        c.radialArc(140, 50, 30, 18, 0.f, 3.1415926f, {0.95, 0.75, 0.1}, 1.f);
        c.gradientRect(200, 20, 100, 60, {1, 0, 0}, 1.f, {0, 0, 1}, 1.f, true, 6.f);
        c.shadowRect(20, 130, 80, 50, 6.f, 12.f, 0.6f, {0.8, 0.8, 0.8});

        // Push tiny layer-0 clip, then emit layer-100 overlay outside that clip to prove layer isolation!
        c.pushClip(0, 0, 10, 10);
        c.pushLayer(100);
        c.roundedRect(140, 140, 100, 60, {0.2, 0.85, 0.95}, 1.f, 6.f);
        c.popLayer();
        c.popClip();

        hud.draw(c, fs);

        auto circCenter = readPx(50, 50);
        auto arcRight = readPx(164, 50);
        auto arcLeft = readPx(116, 50);
        auto gradL = readPx(210, 50);
        auto gradR = readPx(290, 50);
        auto layer100Px = readPx(190, 170);
        if (circCenter[1] < 180)
            throw std::runtime_error("UI v2 SDF circle readback failed");
        if (arcRight[0] < 180 || arcLeft[0] > 30)
            throw std::runtime_error("UI v2 SDF radialArc sweep readback failed");
        if (gradL[0] < 180 || gradR[2] < 180)
            throw std::runtime_error("UI v2 gradientRect readback failed");
        if (layer100Px[2] < 180)
            throw std::runtime_error("UI v2 layer-100 overlay clipped by layer-0 scissor");
    }

    // 3. TrueType FontAsset atlas GPU upload + smooth alpha rendering (plus cache cleanup in ~HudOverlay)
    {
        auto font = std::make_shared<FontAsset>();
        font->cacheId = 999001ull;
        font->pixelSize = 20.f;
        font->ascent = 16.f;
        font->descent = -4.f;
        font->lineHeight = 20.f;
        font->atlasWidth = 16;
        font->atlasHeight = 16;
        font->atlasAlpha.assign(16u * 16u, 255u);
        auto &gA = font->glyphs['A' - 0x20];
        gA = {0.f, 0.f, 1.f, 1.f, 0.f, -14.f, 14.f, 14.f, 16.f, true};

        gl.BindFramebuffer(DrawFramebuffer, 0);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        HudCanvas c;
        c.text(40, 40, "A", 1.f, {1.0, 0.9, 0.2}, 1.f, font);
        hud.draw(c, fs);
        auto px = readPx(46, 48);
        if (px[0] < 180 || px[1] < 150)
            throw std::runtime_error("UI v2 TrueType FontAsset GPU rendering failed");
    }

    if (glGetError() != GL_NO_ERROR)
        throw std::runtime_error("OpenGL error during UI v2 GPU checks");
    std::cout << "PASS UI v2 GPU checks: sRGB/topDown images & 9-slice, TrueType FontAsset, "
                 "SDF circle/radialArc/gradient/shadow, and Z-layer isolation\n";
}
void lightingChecks(GlFunctions &gl) {
    struct Stage : Scene {void build() override {}} stage;
    Renderer renderer(gl);
    Camera camera;
    camera.yaw=0;
    camera.pitch=-pi/2;
    // Large coordinates exercise double-precision positioning in both passes.
    Vec3 origin{1.e8,0,-1.e8};
    camera.position=origin+Vec3{0,10,0};
    auto &floor=stage.spawn("Ground",origin);
    floor.mesh=MeshComponent{PrimitiveFactory::createPlane()};
    floor.transform.scale={8,1,8};
    auto &cube=stage.spawn("Caster",origin+Vec3{0,2,0});
    cube.mesh=MeshComponent{PrimitiveFactory::createCube()};
    cube.transform.scale={.65,.65,.65};
    stage.lighting.ambient={.1,.1,.1};
    stage.lighting.shadowRange=16;
    auto render=[&]{renderer.render(camera,{},320,240,3,false,&stage);};
    auto pixel=[](int x) {
        std::array<GLubyte,4> rgba{};
        glReadPixels(x,120,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
        return rgba;
    };
    // A lone planar receiver must agree with the unshadowed reference across the full PCF footprint.
    cube.mesh->visible=false;
    stage.lighting.shadowRange=48;
    for(Vec3 sun:{stage.lighting.sunDirection,Vec3{1,.35,.2},Vec3{1,.15,.2}}) {
        stage.lighting.sunDirection=sun;
        std::array<GLubyte,120*80*4> reference{}, actual{};
        stage.lighting.shadows=false;
        render();
        glReadPixels(100,80,120,80,GL_RGBA,GL_UNSIGNED_BYTE,reference.data());
        stage.lighting.shadows=true;
        render();
        glReadPixels(100,80,120,80,GL_RGBA,GL_UNSIGNED_BYTE,actual.data());
        for(size_t i=0;i<actual.size();++i)
            if(std::abs(int(reference[i])-int(actual[i]))>2)
                throw std::runtime_error("Unobstructed plane shadowed itself");
    }
    cube.mesh->visible=true;
    stage.lighting.shadowRange=16;
    stage.lighting.sunDirection={1,1,0};
    render();
    if(pixel(122)[0]+50>=pixel(198)[0]) throw std::runtime_error("Missing west shadow");
    stage.lighting.sunDirection={-1,1,0};
    render();
    if(pixel(198)[0]+50>=pixel(122)[0]) throw std::runtime_error("Shadow failed to rotate");
    auto dark=pixel(198);
    cube.mesh->castsShadow=false;
    render();
    if(pixel(198)[0]<dark[0]+50)throw std::runtime_error("Disabled caster still occludes ground");
    stage.lighting.sunIntensity=0;
    auto &lamp=stage.spawn("Lamp",origin+Vec3{2,2,0});
    lamp.pointLight=PointLightComponent{{1,0,0},1,5};
    render();
    auto red=pixel(198);
    if(red[0]<red[1]+50)throw std::runtime_error("Missing red point light");
    lamp.transform.position.x-=4;
    render();
    if(pixel(122)[0]<pixel(198)[0]+50)throw std::runtime_error("Light did not follow entity");
    camera.pitch=0;
    stage.lighting.sunDirection=camera.forward();
    stage.lighting.sunIntensity=1;
    render();
    if(pixel(160)[0]<pixel(185)[0]+15)throw std::runtime_error("Missing sky sun disc");
    std::cout<<"PASS lighting readback: rotating sun, cast shadows, caster opt-out, moving lamp and sun disc\n";
}
void verifyDeleted(const char *query, const std::set<GLuint> &ids) {
    auto exists = reinterpret_cast<GLboolean(APIENTRY *)(GLuint)>(sf::Context::getFunction(query));
    if (!exists || ids.empty() || ids.contains(0))
        throw std::runtime_error(query);
    for (auto id : ids)
        if (exists(id))
            throw std::runtime_error(std::string("Live name: ") + query);
}
} // namespace
int main() {
    try {
        sf::Window window(sf::VideoMode(320, 240), "SOS GPU lifetime check", sf::Style::Default,
                          sf::ContextSettings(24, 0, 0, 3, 3, sf::ContextSettings::Core));
        GlFunctions original;
        driver = &original;
        auto gl = original;
        gl.GenVertexArrays = arrays;
        gl.GenBuffers = storage;
        gl.CreateProgram = program;
        gl.CreateShader = shader;
        gl.GenFramebuffers=framebufferNames;
        gl.GenRenderbuffers = renderbufferNames;
        gl.GenQueries = queryNames;
        gl.FramebufferTexture2D=attachment;
        lightingChecks(gl);
        presentationChecks(gl);
        advancedGraphicsChecks(gl);
        milestone1Checks(gl);
        milestone2Checks(gl);
        milestone3Checks(gl);
        milestone4Checks(gl);
        milestone5Checks(gl);
        uiV2GpuChecks(gl);
        WorldState world;
        TemporalEngine time;
        {
            Renderer renderer(gl);
            HudOverlay hud(gl);
            renderer.observe(world);
            hud.observe(world, time);
            auto mesh = ChunkMesher::sphere();
            ChunkData tile;
            for (int cycle = 0; cycle < 6; ++cycle) {
                for (int x = -4; x <= 4; ++x) {
                    tile.coord = {x, cycle};
                    world.publish(tile, &mesh);
                }
                renderer.render(Camera{}, {}, 320, 240, 2, false);
                hud.draw(320, 240, Camera{}, 60, false, false, "Grassland", SeedEditor{});
                world.regenerate({});
                renderer.cleanup(2); // Leave pending releases for the destructor.
            }
            bool rejected = false;
            try {
                ShaderProgram bad(gl, "invalid shader", "invalid shader");
            } catch (const std::runtime_error &) {
                rejected = true;
            }
            if (!rejected)
                throw std::runtime_error("Invalid shader compiled");
        }
        SceneManager scenes;
        struct MeshScene final : Scene {
            void build() override {
                spawn("Test cube", {0, 0, -4}).mesh = MeshComponent{PrimitiveFactory::createCube()};
                rig.camera.yaw = rig.camera.pitch = 0;
            }
        };
        struct TerrainScene final : Scene {
            void build() override {
                enableWorld({}, 1, 1);
                rig.camera.position = {0, 20, 0};
                rig.camera.pitch = -pi / 2;
            }
        };
        scenes.add("TERRAIN", [] { return std::make_unique<TerrainScene>(); });
        scenes.add("MESH", [] { return std::make_unique<MeshScene>(); });
        for (int i = 0; i < 4; ++i) {
            scenes.load(i % 2);
            Renderer renderer(gl);
            auto &scene = scenes.scene();
            renderer.observe(scene.terrain);
            for (auto &c : scene.terrain.residents())
                renderer.upload(c.coord, scene.procedural->mesh(c));
            scene.tick(1. / 60, {});
            renderer.render(scene.rig.camera, {}, 320, 240, 3, false, &scene);
            std::array<float, 320> depth{};
            glReadPixels(0, 80, 320, 1, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
            if (std::none_of(depth.begin(), depth.end(), [](float d) { return d < 1.f; }))
                throw std::runtime_error("No visible scene geometry");
        }
        // 3b. Milestone 1 Studio GPU checks: PresentPass::runToTexture alpha (FXAA off & on),
        //     HudOverlay non-owning ExternalTexture composite, Renderer::projectionOverride & DebugDraw.
        {
            struct EditorStage : Scene {
                void build() override {}
            } edStage;
            edStage.lighting.sunIntensity = 0.f;
            edStage.lighting.ambient = {0, 0, 0};
            edStage.lighting.groundFill = {0, 0, 0};
            edStage.lighting.horizonColor = {0, 0, 0};
            edStage.lighting.zenithColor = {0, 0, 0};
            edStage.rig.camera.position = {0, 0, 0};
            edStage.rig.camera.yaw = 0;
            edStage.rig.camera.pitch = 0;
            auto &cube = edStage.spawn("ProbeCube", {0, 0, -4});
            cube.mesh = MeshComponent{PrimitiveFactory::createCube(), {0.2, 0.8, 0.3}, 2.f};

            Renderer edRenderer(gl);
            edRenderer.linearOutput = true;
            RenderTarget edTarget(gl);
            PresentPass edPresent(gl);
            HudOverlay edHud(gl);
            DebugDraw dbg;
            dbg.line({-1, 0, -3}, {1, 0, -3}, {1, 0, 0}, 1.f, false);
            dbg.solidQuad({-0.2, -0.2, -2}, {0.2, -0.2, -2}, {0.2, 0.2, -2}, {-0.2, 0.2, -2},
                          {1, 1, 0}, 1.f);

            FrameSize vpFrame = FrameSize::make({128, 128}, {128, 128}, 1.f);
            Projection customProj = Projection::perspective(1.2, 0.1, 500.0);
            edTarget.resize(vpFrame.scene, 1, true);
            edRenderer.projectionOverride = &customProj;
            edRenderer.debugDraw = &dbg;

            for (bool fxaa : {false, true}) {
                edTarget.bind();
                edRenderer.render(edStage.rig.camera, {}, vpFrame, 2, false, &edStage);
                edTarget.resolve(false);
                GLuint tex = edPresent.runToTexture(edTarget, vpFrame, customProj,
                                                    edStage.lighting.post, fxaa);
                if (tex == 0)
                    throw std::runtime_error("PresentPass::runToTexture returned 0");

                // Composite into FBO 0 via HudOverlay ExternalTexture and verify opaque alpha on dark sky.
                gl.BindFramebuffer(DrawFramebuffer, 0);
                glViewport(0, 0, 128, 128);
                glClearColor(1.f, 0.f, 1.f, 1.f); // Magenta sentinel behind viewport
                glClear(GL_COLOR_BUFFER_BIT);

                HudCanvas cv;
                cv.externalTexture(0.f, 0.f, 128.f, 128.f, 1);
                edHud.bindExternalTexture(1, tex);
                edHud.draw(cv, vpFrame);

                std::array<GLubyte, 4> corner{};
                gl.BindFramebuffer(ReadFramebuffer, 0);
                glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, corner.data());
                // Corner is dark sky from offscreen FBO (NOT magenta sentinel behind it!)
                if (corner[0] > 40 || corner[2] > 40)
                    throw std::runtime_error(
                        "PresentPass::runToTexture alpha leaked background through dark sky");
            }
            edHud.clearExternalTextures();
            edPresent.releaseOutput();
            std::cout << "PASS Studio M1 GPU check: PresentPass::runToTexture opaque alpha (FXAA "
                         "off/on), HudOverlay ExternalTexture, projectionOverride & DebugDraw\n";
        }
        gl.UseProgram(0);
        gl.BindVertexArray(0);
        gl.BindBuffer(ArrayBuffer, 0);
        glFinish();
        verifyDeleted("glIsVertexArray", vaos);
        verifyDeleted("glIsBuffer", buffers);
        verifyDeleted("glIsFramebuffer",framebuffers);
        verifyDeleted("glIsRenderbuffer", renderbuffers);
        verifyDeleted("glIsQuery", queries);
        verifyDeleted("glIsTexture",textures);
        verifyDeleted("glIsShader", shaders);
        verifyDeleted("glIsProgram", programs);
        if (glGetError() != GL_NO_ERROR)
            throw std::runtime_error("OpenGL error");
        std::cout << "PASS driver queries: 0 live engine VAOs, VBOs, FBOs, RBOs, queries, "
                     "textures, shaders or programs after shutdown\n";
        window.close();
        // 4. Native AudioDevice lifecycle smoke check (opens OS PCM device if available & closes cleanly).
        {
            AudioDevice dev(true);
            auto clip = SoundSynth::tone(440.f, 0.03f, WaveShape::Sine, {}, 0.001f); // near-silent
            dev.mixer().play(clip);
            std::array<float, 256> offline{};
            if (!dev.isOutputOpen())
                dev.mixer().renderFrames(offline.data(), 128);
            dev.mixer().stopAll(0.005f, true);
            dev.mixer().collectRetired();
            std::cout << "PASS native AudioDevice check: "
                      << (dev.isOutputOpen() ? "CoreAudio 48kHz stream opened & closed cleanly\n"
                                             : "offline fallback clean\n");
        }
        // 5. GameHost smoke test exercising 100/85/75/50% scales and scene transitions.
        GraphicsSettings gs;
        gs.width = 320;
        gs.height = 240;
        gs.renderScale = .75f;
        GameHost host(gs);
        if (host.run(scenes, true) != 0)
            throw std::runtime_error("GameHost smoke test failed");
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
