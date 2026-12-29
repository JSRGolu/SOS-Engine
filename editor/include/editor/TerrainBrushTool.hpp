#pragma once
#include "editor/EditorCamera.hpp"
#include "editor/EditorState.hpp"
#include "editor/UndoStack.hpp"
#include "render/DebugDraw.hpp"
#include "render/FrameSize.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sos::editor {

enum class TerrainBrushMode : std::uint8_t {
    RaiseLower = 0,
    Smooth,
    Flatten,
    Noise,
    Hole,
    Paint,
    FoliageScatter
};

struct TerrainBrushSettings {
    bool enabled = false;
    TerrainBrushMode mode = TerrainBrushMode::RaiseLower;
    float radius = 6.0f;
    float strength = 0.65f;
    float falloff = 0.55f;
    float flattenHeight = 0.0f;
    int paintLayer = 1; // 0..3
    float foliageSpacing = 2.2f;
    float foliageMinScale = 0.75f;
    float foliageMaxScale = 1.45f;
    float foliageMaxSlopeDeg = 35.f;
    bool foliageAlignNormal = true;
    int foliageKind = 0; // 0 = Pine Tree (Cylinder+Sphere), 1 = Rock (Sphere), 2 = Pillar/Crate (Cube)
};

struct TerrainBrushHit {
    bool hit = false;
    std::uint64_t entityId = 0;
    Vec3 worldPos{};
    Vec3 worldNormal{0, 1, 0};
};

/// Dirty-rect Undo/Redo command storing only the modified sub-rectangle of a TerrainAsset.
class TerrainStrokeCommand : public EditorCommand {
    std::string label_;
    std::uint64_t entityId_ = 0;
    int x0_ = 0, z0_ = 0, x1_ = 0, z1_ = 0;
    int cx0_ = 0, cz0_ = 0, cx1_ = 0, cz1_ = 0;
    std::vector<float> beforeH_, afterH_;
    std::vector<std::uint8_t> beforeS_, afterS_;
    std::vector<std::uint8_t> beforeHoles_, afterHoles_;

    void applyState(Scene &scene, const std::vector<float> &h, const std::vector<std::uint8_t> &s,
                    const std::vector<std::uint8_t> &holes) const;

  public:
    TerrainStrokeCommand(std::string label, std::uint64_t entityId, int x0, int z0, int x1, int z1,
                         int cx0, int cz0, int cx1, int cz1, std::vector<float> beforeH,
                         std::vector<float> afterH, std::vector<std::uint8_t> beforeS,
                         std::vector<std::uint8_t> afterS, std::vector<std::uint8_t> beforeHoles,
                         std::vector<std::uint8_t> afterHoles);
    std::string label() const override { return label_; }
    void execute(Scene &scene) override { applyState(scene, afterH_, afterS_, afterHoles_); }
    void undo(Scene &scene) override { applyState(scene, beforeH_, beforeS_, beforeHoles_); }
};

/// Undo/Redo command for Terrain Foliage Scatter / Erase strokes.
class FoliageStrokeCommand : public EditorCommand {
    std::string label_;
    std::uint64_t entityId_ = 0;
    bool createdEntity_ = false;
    std::string createdEntityJson_;
    std::vector<MeshInstance> beforeInstances_;
    std::vector<MeshInstance> afterInstances_;

  public:
    FoliageStrokeCommand(std::string label, std::uint64_t entityId, bool createdEntity,
                         std::string createdEntityJson, std::vector<MeshInstance> beforeInstances,
                         std::vector<MeshInstance> afterInstances);
    std::string label() const override { return label_; }
    void execute(Scene &scene) override;
    void undo(Scene &scene) override;
};

/// Interactive blank-canvas terrain sculpting, 4-layer splat painting, and foliage scatter tool.
class TerrainBrushTool {
    bool stroking_ = false;
    bool foliageMode_ = false;
    bool foliageExistedBefore_ = false;
    std::uint64_t strokeEntityId_ = 0;
    std::uint64_t foliageEntityId_ = 0;
    std::string strokeLabel_;
    int dirtyX0_ = 0, dirtyZ0_ = 0, dirtyX1_ = -1, dirtyZ1_ = -1;
    int dirtyCx0_ = 0, dirtyCz0_ = 0, dirtyCx1_ = -1, dirtyCz1_ = -1;
    std::vector<float> snapshotH_;
    std::vector<std::uint8_t> snapshotS_;
    std::vector<std::uint8_t> snapshotHoles_;
    std::vector<MeshInstance> snapshotFoliage_;
    int snapW_ = 0, snapH_ = 0;
    std::uint64_t scatterRng_ = 0x9E3779B97F4A7C15ull;

    void expandDirty(int x0, int z0, int x1, int z1, int w, int h);

  public:
    bool isStroking() const { return stroking_; }

    /// Finds the active terrain entity (selected entity if it has TerrainComponent, else first terrain).
    static Entity resolveActiveTerrain(const Scene &scene, std::uint64_t selectedId);

    /// Raycasts from viewport pixel against the active terrain (or any terrain in scene).
    static TerrainBrushHit hitTest(const Scene &scene, const EditorCamera &cam, double vpX,
                                   double vpY, const FrameSize &vpFrame,
                                   std::uint64_t preferredTerrainId = 0);

    bool beginStroke(Scene &scene, std::uint64_t terrainEntityId, const TerrainBrushSettings &cfg);
    void applyStamp(Scene &scene, std::uint64_t terrainEntityId, Vec3 worldHit, double dt,
                    bool shiftHeld, const TerrainBrushSettings &cfg);
    void endStroke(Scene &scene, UndoStack &undo);

    /// One-click splatmap & world helpers (all Undo-recorded).
    static bool fillLayer(Scene &scene, UndoStack &undo, std::uint64_t terrainEntityId, int layer);
    static bool autoPaintSlopes(Scene &scene, UndoStack &undo, std::uint64_t terrainEntityId,
                                int cliffLayer, float slopeDegrees = 32.f);
    static bool autoPaintAltitude(Scene &scene, UndoStack &undo, std::uint64_t terrainEntityId,
                                  int lowLayer, int highLayer, float splitY = 2.0f);
    static std::uint64_t spawnWaterPlane(Scene &scene, UndoStack &undo, EditorState &state,
                                         float waterY, float size = 80.f);

    /// Projects terrain-conforming outer & falloff brush rings into DebugDraw.
    static void emitBrushRing(DebugDraw &dbg, const TerrainAsset &ta, Vec3 terrainOrigin,
                              Vec3 worldHit, const TerrainBrushSettings &cfg);
};

} // namespace sos::editor
