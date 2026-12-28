#pragma once
#include "render/Camera.hpp"
#include "render/DebugDraw.hpp"
#include "render/FrameSize.hpp"
#include "render/MaterialAsset.hpp"
#include "render/Projection.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace filament {
class Engine;
class Material;
class Renderer;
class SwapChain;
class Texture;
class View;
} // namespace filament

namespace sos {

class FilamentHudRenderer;

enum class ViewportShadingMode : std::uint8_t {
    Wireframe = 0,
    Solid,
    MaterialPreview,
    Rendered
};

struct RenderStats {
    std::uint32_t drawCalls = 0;
    std::uint32_t triangles = 0;
    std::uint32_t rebuildCount = 0;
    std::uint32_t cachedRenderables = 0;
    std::uint32_t activeInstances = 0;
    std::uint32_t activeParticles = 0;
    std::uint32_t activeTrails = 0;
};

struct FilamentRendererConfig {
    void *nativeWindow = nullptr;
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    bool preferOpenGl = false;
    bool headlessOffscreen = false;
    std::string materialsDir = "materials";
};

/// Google Filament (Vulkan / Metal / OpenGL) 3D renderer replacing legacy OpenGL 3.3 Core.
class FilamentRenderer {
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    explicit FilamentRenderer(const FilamentRendererConfig &cfg);
    ~FilamentRenderer();
    FilamentRenderer(const FilamentRenderer &) = delete;
    FilamentRenderer &operator=(const FilamentRenderer &) = delete;

    bool valid() const;
    std::string backendName() const;

    filament::Engine *engine() const;
    filament::Renderer *renderer() const;
    filament::SwapChain *swapChain() const;
    filament::View *overlayView() const;
    FilamentHudRenderer *hud() const;

    /// Renders a Scene directly to the swap chain (optionally with an overlay HUD pass).
    bool renderScene(const Scene &scene, const Camera &cam, const Projection &proj,
                     const FrameSize &frame, float dt,
                     ViewportShadingMode shading = ViewportShadingMode::Rendered,
                     const DebugDraw *dbg = nullptr,
                     const std::function<void(filament::View &, FilamentHudRenderer &)> &hudCb = {});

    /// Renders a Scene into an off-screen RenderTarget texture (for docked Studio viewport).
    filament::Texture *renderSceneToTexture(const Scene &scene, const Camera &cam,
                                            const Projection &proj, std::uint32_t width,
                                            std::uint32_t height, float dt,
                                            ViewportShadingMode shading = ViewportShadingMode::Rendered,
                                            const DebugDraw *dbg = nullptr);

    /// Renders only the 2D HUD/UI overlayView onto the SwapChain (used after renderSceneToTexture).
    bool presentOverlay(const FrameSize &frame,
                        const std::function<void(filament::View &, FilamentHudRenderer &)> &hudCb,
                        const std::function<void()> &afterRender = {});

    /// Configures anti-aliasing on the primary scene view (FXAA, MSAA, and/or TAA).
    void setAntialiasing(bool fxaa, bool msaa = false, int msaaSamples = 4, bool taa = false);

    /// Configures dynamic resolution render scale [0.25..2.0] on the primary scene view.
    void setRenderScale(float scale);

    /// Registers a compiled .filamat material blob by name for runtime custom material lookup.
    bool registerCustomMaterial(const std::string &name, const void *data, std::size_t size);
    filament::Material *findCustomMaterial(const std::string &name) const;

    /// Triggers GPU picking at (x, y) inside the scene view; returns last resolved UUID.
    std::uint64_t pickEntity(std::uint32_t x, std::uint32_t y);

    std::vector<std::string> gltfAnimationNames(const std::string &path) const;
    std::optional<WorldTransform> gltfBoneWorldTransform(std::uint64_t entityUuid,
                                                         const std::string &boneName) const;
    std::vector<std::string> gltfBoneNames(std::uint64_t entityUuid) const;
    RenderStats lastStats() const;

    void resizeSwapChain(std::uint32_t width, std::uint32_t height);
    void shutdown();
};

} // namespace sos
