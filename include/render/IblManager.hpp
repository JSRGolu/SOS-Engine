#pragma once
#include "scene/SceneLighting.hpp"
#include <string>

namespace filament {
class Engine;
class IndirectLight;
class Scene;
class Skybox;
class Texture;
} // namespace filament

namespace sos {

/// Manages HDRI / procedural skybox & prefiltered IBL (IndirectLight + Skybox) for Filament.
class IblManager {
  public:
    void init(filament::Engine *engine);
    void clear();

    /// Updates scene's IndirectLight & Skybox from SceneLighting (or studio LookDev IBL).
    void sync(filament::Scene *scene, const SceneLighting &lighting, bool studioLookDev);

    filament::IndirectLight *indirectLight() const { return indirectLight_; }
    filament::Skybox *skybox() const { return skybox_; }

  private:
    void destroyResources();
    void buildFromEquirect(const float *rgb32f, unsigned width, unsigned height, float intensity,
                           float rotationDeg);
    void buildProceduralSky(const SceneLighting &lighting, bool studioLookDev);

    filament::Engine *engine_ = nullptr;
    filament::Scene *attachedScene_ = nullptr;
    filament::Texture *equirectTex_ = nullptr;
    filament::Texture *skyboxCube_ = nullptr;
    filament::Texture *iblCube_ = nullptr;
    filament::IndirectLight *indirectLight_ = nullptr;
    filament::Skybox *skybox_ = nullptr;

    std::string cachedHdriPath_;
    bool cachedStudio_ = false;
    Vec3 cachedHorizon_{};
    Vec3 cachedZenith_{};
    Vec3 cachedGround_{};
    Vec3 cachedSunDir_{};
    float cachedEffectiveIntensity_ = -1.0f;
    float cachedRotationDeg_ = 0.0f;
};

} // namespace sos
