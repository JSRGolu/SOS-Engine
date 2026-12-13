#pragma once
#include "core/Math.hpp"
#include "scene/ColliderComponent.hpp"
#include <cstdint>
#include <optional>
#include <vector>

namespace sos {
class Scene;

struct NavCell {
    int x = 0, z = 0;
    bool operator==(const NavCell &) const = default;
};

struct NavQuery {
    bool allowDiagonal = true;
    bool smooth = true;
    int snapRadius = 4;
    double waypointY = 0.0;
};

struct NavPath {
    bool found = false;
    std::vector<Vec3> waypoints;
    std::vector<NavCell> cells;
    int totalCost = 0;
};

/// Deterministic 2D weighted navigation grid with fixed-point A*, corner-safe diagonals,
/// line-of-sight string-pulling, and automatic baking from Scene colliders (including OBBs).
class NavGrid {
    double originX_ = 0.0, originZ_ = 0.0, cellSize_ = 1.0;
    int width_ = 0, height_ = 0;
    std::vector<std::uint8_t> costs_; // 0 = blocked, 1 = normal, 2..254 = higher traversal cost

    int index(int x, int z) const { return z * width_ + x; }

  public:
    NavGrid() = default;
    NavGrid(double originX, double originZ, int width, int height, double cellSize = 1.0,
            std::uint8_t defaultCost = 1);

    /// Bakes walkability from all active static colliders in `scene` matching `obstacleMask`.
    /// Probes at height `probeY` (default clears a y=0 floor while catching walls/pillars/OBBs).
    static NavGrid bakeFromScene(const Scene &scene, Vec3 minXZ, Vec3 maxXZ, double cellSize = 0.5,
                                 double agentRadius = 0.45,
                                 std::uint32_t obstacleMask = PhysicsLayer::Default |
                                                              PhysicsLayer::World,
                                 double probeY = 0.65);

    int width() const { return width_; }
    int height() const { return height_; }
    double cellSize() const { return cellSize_; }
    double originX() const { return originX_; }
    double originZ() const { return originZ_; }

    bool inBounds(int x, int z) const { return x >= 0 && z >= 0 && x < width_ && z < height_; }
    std::uint8_t costAt(int x, int z) const {
        return inBounds(x, z) ? costs_[std::size_t(index(x, z))] : 0u;
    }
    bool isWalkable(int x, int z) const { return costAt(x, z) > 0u; }

    void setCost(int x, int z, std::uint8_t cost);
    void setBlocked(int x, int z, bool blocked, std::uint8_t unblockedCost = 1);
    /// Marks or clears a world-space OBB obstacle/zone inflated by `agentRadius`.
    void markBoxObstacle(Vec3 center, Vec3 half, Quat orientation, double agentRadius, bool blocked,
                         std::uint8_t unblockedCost = 1);
    void markCostZone(Vec3 center, Vec3 half, Quat orientation, std::uint8_t cost);

    NavCell worldToGrid(Vec3 pos) const;
    Vec3 gridToWorld(NavCell cell, double y = 0.0) const;
    std::optional<NavCell> nearestWalkable(NavCell seed, int maxRadius = 4) const;

    /// Supercover grid line-of-sight check (never cuts wall corners or high-cost zones).
    bool hasLineOfSight(NavCell a, NavCell b, std::uint8_t maxAllowedCost = 254) const;

    /// Bit-exact deterministic A* pathfinding with optional LOS string-pulling smoothing.
    NavPath findPath(Vec3 start, Vec3 goal, const NavQuery &query = {}) const;
};

} // namespace sos
