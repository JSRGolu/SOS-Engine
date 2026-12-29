#pragma once
#include "render/DebugDraw.hpp"
#include <utils/Entity.h>
#include <cstddef>

namespace filament {
class Engine;
class IndexBuffer;
class Material;
class MaterialInstance;
class Scene;
class VertexBuffer;
} // namespace filament

namespace sos {

/// Converts sos::DebugDraw CPU line/triangle lists into depth-tested and X-ray Filament renderables.
class DebugRenderer {
  public:
    void init(filament::Engine *engine, filament::Scene *scene, const filament::Material *debugMat,
              const filament::Material *xrayMat = nullptr);
    void clear();

    void uploadAndSync(const DebugDraw &dbg);
    void clearLines();

  private:
    void destroyBatches();

    filament::Engine *engine_ = nullptr;
    filament::Scene *scene_ = nullptr;
    const filament::Material *mat_ = nullptr;
    const filament::Material *xrayMat_ = nullptr;
    filament::MaterialInstance *matInst_ = nullptr;
    filament::MaterialInstance *xrayMatInst_ = nullptr;

    struct Batch {
        utils::Entity entity{};
        filament::VertexBuffer *vb = nullptr;
        filament::IndexBuffer *ib = nullptr;
        std::size_t capVerts = 0;
        std::size_t capIndices = 0;
        bool inScene = false;
    };
    Batch depthLineBatch_{};
    Batch xrayLineBatch_{};
    Batch xrayTriBatch_{};
};

} // namespace sos
