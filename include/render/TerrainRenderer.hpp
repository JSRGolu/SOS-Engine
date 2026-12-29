#pragma once
#include "render/MaterialAsset.hpp"
#include "scene/Scene.hpp"
#include <utils/Entity.h>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace filament {
class Engine;
class IndexBuffer;
class Material;
class MaterialInstance;
class Scene;
class Texture;
class VertexBuffer;
} // namespace filament

namespace sos {

/// Streams dirty TerrainAsset heightfield patches and RGBA8 splatmaps into Filament renderables.
class TerrainRenderer {
  public:
    using LayerTextureFn = std::function<filament::Texture *(const TerrainLayer &)>;

    void init(filament::Engine *engine, filament::Scene *scene,
              const filament::Material *terrainMat, const filament::Material *wireMat = nullptr);
    void clear();

    void sync(const Scene &scene, const LayerTextureFn &resolveLayerTex, bool wireframe = false);
    void accumulateStats(std::uint32_t &drawCalls, std::uint32_t &triangles) const;

  private:
    struct GpuPatch {
        std::uint32_t version = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t wireIndexCount = 0;
        utils::Entity entity{};
        filament::VertexBuffer *vb = nullptr;
        filament::IndexBuffer *ib = nullptr;
        filament::IndexBuffer *wireIb = nullptr;
        bool inScene = false;
        bool boundWireframe = false;
    };

    struct GpuTerrain {
        std::uint32_t layoutVersion = 0;
        std::uint32_t splatVersion = 0;
        int splatW = 0;
        int splatH = 0;
        filament::Texture *splatTex = nullptr;
        filament::MaterialInstance *matInst = nullptr;
        filament::MaterialInstance *wireMatInst = nullptr;
        bool hasBoundMatParams = false;
        filament::Texture *boundSplatTex = nullptr;
        filament::Texture *boundLayers[4] = {};
        float boundScales[4] = {};
        float boundRoughness[4] = {};
        Vec3 boundTints[4] = {};
        std::vector<GpuPatch> patches;
    };

    void destroyTerrain(GpuTerrain &gt);

    filament::Engine *engine_ = nullptr;
    filament::Scene *scene_ = nullptr;
    const filament::Material *mat_ = nullptr;
    const filament::Material *wireMat_ = nullptr;
    std::unordered_map<std::uint64_t, GpuTerrain> terrains_;
};

} // namespace sos
