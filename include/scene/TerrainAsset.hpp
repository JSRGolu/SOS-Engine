#pragma once
#include "core/Math.hpp"
#include "physics/Ray.hpp"
#include "render/MaterialAsset.hpp"
#include "scene/ColliderComponent.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sos {

/// One PBR texture layer (out of 4) painted onto an authored heightfield terrain.
struct TerrainLayer {
    std::string name = "Layer";
    ProceduralTexture texture = ProceduralTexture::Grass;
    TextureImagePtr customAlbedo;
    TextureImagePtr customNormal;
    float uvScale = 0.22f;
    float roughness = 0.88f;
    float metallic = 0.0f;
    float normalStrength = 1.0f;
    Vec3 tint{1.0, 1.0, 1.0};
};

struct TerrainPatch {
    int x0 = 0, z0 = 0; // inclusive cell start
    int x1 = 0, z1 = 0; // exclusive cell end
    float minY = 0.f;
    float maxY = 0.f;
    std::uint64_t version = 1;
};

struct TerrainRayHit {
    double distance = 0.0;
    Vec3 localPoint{};
    Vec3 localNormal{0, 1, 0};
};

/// Authored blank-canvas heightfield terrain (pure headless SosCore).
/// 1:1 aligned with Jolt HeightFieldShape (64/128/256/512, row-major float heights,
/// FLT_MAX hole sentinel, dirty-rect sub-updates).
struct TerrainAsset {
    static constexpr int kPatchCells = 32;
    static constexpr float kNoCollisionHeight = std::numeric_limits<float>::max();

    struct DirtyRect {
        int minX = 0, minZ = 0, maxX = 0, maxZ = 0;
        bool dirty = false;
    };

    int width = 128;        // vertex columns (1:1 with Jolt mSampleCount)
    int height = 128;       // vertex rows
    float cellSize = 1.0f;  // world meters per cell

    std::vector<float> heights;        // width * height (real vertex elevations; holes stored in holes[])
    std::vector<std::uint8_t> splats;  // width * height * 4 (RGBA8 weights summing to 255)
    std::vector<std::uint8_t> holes;   // (width - 1) * (height - 1) (0 = solid, 1 = hole)
    std::array<TerrainLayer, 4> layers{};

    std::string sourcePath;
    int patchCols = 0;
    int patchRows = 0;
    std::vector<TerrainPatch> patches;
    std::uint64_t splatVersion = 1;
    std::uint64_t layoutVersion = 1;
    DirtyRect physicsDirtyRect{};

    TerrainAsset();

    /// Resets terrain to a flat blank canvas at y = 0.0 with default 4-layer PBR palette.
    void reset(int newWidth = 128, int newHeight = 128, float newCellSize = 1.0f);

    static std::shared_ptr<TerrainAsset> createFlat(int gridSize = 128, float cellSize = 1.0f);

    bool valid() const {
        return width >= 2 && height >= 2 && cellSize > 1e-4f &&
               heights.size() == std::size_t(width) * std::size_t(height) &&
               splats.size() == std::size_t(width) * std::size_t(height) * 4u &&
               holes.size() == std::size_t(width - 1) * std::size_t(height - 1);
    }

    float worldWidth() const { return float(width - 1) * cellSize; }
    float worldDepth() const { return float(height - 1) * cellSize; }
    float halfWidth() const { return worldWidth() * 0.5f; }
    float halfDepth() const { return worldDepth() * 0.5f; }

    /// Converts local XZ (centered around 0,0) to fractional grid coordinates [0..width-1, 0..height-1].
    void localToGrid(double localX, double localZ, double &gx, double &gz) const {
        gx = (localX + double(halfWidth())) / double(cellSize);
        gz = (localZ + double(halfDepth())) / double(cellSize);
    }
    Vec3 gridToLocal(int x, int z) const {
        return {double(x) * double(cellSize) - double(halfWidth()), double(heightAt(x, z)),
                double(z) * double(cellSize) - double(halfDepth())};
    }

    float heightAt(int x, int z) const;
    void setHeightAt(int x, int z, float y);
    bool isHoleSample(int x, int z) const;
    bool isCellHole(int cx, int cz) const;
    void setCellHole(int cx, int cz, bool hole);
    void clearPhysicsDirtyRect() { physicsDirtyRect.dirty = false; }

    std::array<std::uint8_t, 4> splatAt(int x, int z) const;
    void setSplatAt(int x, int z, std::array<std::uint8_t, 4> w);

    /// Exact barycentric height & normal in terrain-local space (matches rendered triangles).
    bool inLocalBounds(double localX, double localZ) const;
    bool isHoleAt(double localX, double localZ) const;
    double sampleHeight(double localX, double localZ) const;
    Vec3 sampleNormal(double localX, double localZ) const;

    /// Fast patch-culled 2D DDA + Moller-Trumbore triangle raycast in terrain-local space.
    std::optional<TerrainRayHit> raycastLocal(Ray localRay, double maxDistance) const;

    /// Recomputes [minY, maxY] and bumps version for all patches overlapping vertex rect [x0..x1, z0..z1].
    void markDirtyRect(int x0, int z0, int x1, int z1, bool splatChanged = false);
    void rebuildPatchTable();

    /// Compact binary `.sosterrain` persistence (magic "SOST", v1).
    bool saveBinary(const std::string &path) const;
    bool loadBinary(const std::string &path);
};

using TerrainAssetPtr = std::shared_ptr<TerrainAsset>;

/// Attachable authored heightfield terrain component (pure headless SosCore).
struct TerrainComponent {
    TerrainAssetPtr asset;
    std::string terrainPath; // Project-relative `.sosterrain` path
    bool visible = true;
    bool castsShadow = false;
    std::uint32_t layer = PhysicsLayer::World;
    std::uint32_t mask = PhysicsLayer::All;

    bool collidesWith(const ColliderComponent &c) const {
        return (layer & c.mask) != 0 && (c.layer & mask) != 0;
    }
};

} // namespace sos
