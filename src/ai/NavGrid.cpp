#include "ai/NavGrid.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace sos {

NavGrid::NavGrid(double originX, double originZ, int width, int height, double cellSize,
                 std::uint8_t defaultCost)
    : originX_(originX), originZ_(originZ), cellSize_(std::max(0.05, cellSize)),
      width_(std::max(0, width)), height_(std::max(0, height)),
      costs_(std::size_t(width_) * std::size_t(height_), defaultCost) {}

NavGrid NavGrid::bakeFromScene(const Scene &scene, Vec3 minXZ, Vec3 maxXZ, double cellSize,
                               double agentRadius, std::uint32_t obstacleMask, double probeY) {
    double minX = std::min(minXZ.x, maxXZ.x), maxX = std::max(minXZ.x, maxXZ.x);
    double minZ = std::min(minXZ.z, maxXZ.z), maxZ = std::max(minXZ.z, maxXZ.z);
    double cs = std::max(0.05, cellSize);
    int w = std::max(1, int(std::ceil((maxX - minX) / cs)));
    int h = std::max(1, int(std::ceil((maxZ - minZ) / cs)));
    NavGrid grid(minX, minZ, w, h, cs, 1u);

    struct ObstacleBox {
        Vec3 center;
        Vec3 extent;
    };
    std::vector<ObstacleBox> obstacles;
    for (const auto &e : scene.entities()) {
        const auto *col = e.tryGet<ColliderComponent>();
        if (!e.active() || !col || col->isTrigger)
            continue;
        if ((col->layer & obstacleMask) == 0u)
            continue;
        if (const auto *rb = e.tryGet<RigidBodyComponent>(); rb && rb->inverseMass > 0.0)
            continue; // Ignore dynamic actors during static nav baking
        Vec3 pos = scene.worldTransform(e, false).position;
        Vec3 ext = col->shape == Shape::Box
                       ? col->half
                       : Vec3{float(col->radius),
                              float(col->radius + (col->shape == Shape::Capsule ? col->segment : 0.0)),
                              float(col->radius)};
        // Skip floors strictly below the agent probe sphere
        if (pos.y + ext.y < probeY - agentRadius * 0.5)
            continue;
        obstacles.push_back({pos, ext});
    }

    struct ActiveTerrain {
        const TerrainAsset *asset = nullptr;
        Vec3 origin{};
    };
    std::vector<ActiveTerrain> terrains;
    for (const auto &e : scene.entities()) {
        if (const auto *tc = e.tryGet<TerrainComponent>();
            e.active() && tc && tc->asset && tc->asset->valid())
            terrains.push_back({tc->asset.get(), scene.worldTransform(e, false).position});
    }
    const double minWalkableNormalY = std::cos(42.0 * pi / 180.0);

    const float probeR = float(std::max(0.05, agentRadius));

    for (int gz = 0; gz < h; ++gz) {
        for (int gx = 0; gx < w; ++gx) {
            Vec3 cellPos = grid.gridToWorld({gx, gz}, probeY);
            double groundY = 0.0;
            bool blockedByTerrain = false;
            for (const auto &tr : terrains) {
                double lx = cellPos.x - tr.origin.x;
                double lz = cellPos.z - tr.origin.z;
                if (!tr.asset->inLocalBounds(lx, lz))
                    continue;
                if (tr.asset->isHoleAt(lx, lz)) {
                    blockedByTerrain = true;
                    break;
                }
                Vec3 n = tr.asset->sampleNormal(lx, lz);
                if (n.y < minWalkableNormalY) {
                    blockedByTerrain = true;
                    break;
                }
                groundY = tr.origin.y + tr.asset->sampleHeight(lx, lz);
            }
            if (blockedByTerrain) {
                grid.setBlocked(gx, gz, true);
                continue;
            }
            Vec3 probePos{cellPos.x, float(groundY + probeY), cellPos.z};
            for (const auto &obs : obstacles) {
                if (std::abs(probePos.x - obs.center.x) <= obs.extent.x + probeR &&
                    std::abs(probePos.y - obs.center.y) <= obs.extent.y + probeR &&
                    std::abs(probePos.z - obs.center.z) <= obs.extent.z + probeR) {
                    grid.setBlocked(gx, gz, true);
                    break;
                }
            }
        }
    }
    return grid;
}

void NavGrid::setCost(int x, int z, std::uint8_t cost) {
    if (inBounds(x, z))
        costs_[std::size_t(index(x, z))] = cost;
}

void NavGrid::setBlocked(int x, int z, bool blocked, std::uint8_t unblockedCost) {
    setCost(x, z, blocked ? 0u : std::max<std::uint8_t>(1u, unblockedCost));
}

void NavGrid::markBoxObstacle(Vec3 center, Vec3 half, Quat orientation, double agentRadius,
                              bool blocked, std::uint8_t unblockedCost) {
    Quat invQ = glm::inverse(glm::normalize(orientation));
    Vec3 ext{std::abs(half.x) + std::abs(half.z), half.y, std::abs(half.x) + std::abs(half.z)};

    NavCell lo = worldToGrid({center.x - ext.x - agentRadius, 0.0, center.z - ext.z - agentRadius});
    NavCell hi = worldToGrid({center.x + ext.x + agentRadius, 0.0, center.z + ext.z + agentRadius});
    int x0 = std::max(0, lo.x), x1 = std::min(width_ - 1, hi.x);
    int z0 = std::max(0, lo.z), z1 = std::min(height_ - 1, hi.z);

    float rad = float(std::max(0.02, agentRadius));
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            Vec3 d = rotateVec(invQ, gridToWorld({gx, gz}, center.y) - center);
            if (std::abs(d.x) <= half.x + rad && std::abs(d.z) <= half.z + rad)
                setBlocked(gx, gz, blocked, unblockedCost);
        }
    }
}

void NavGrid::markCostZone(Vec3 center, Vec3 half, Quat orientation, std::uint8_t cost) {
    Quat invQ = glm::inverse(glm::normalize(orientation));
    Vec3 ext{std::abs(half.x) + std::abs(half.z), half.y, std::abs(half.x) + std::abs(half.z)};

    NavCell lo = worldToGrid({center.x - ext.x, 0.0, center.z - ext.z});
    NavCell hi = worldToGrid({center.x + ext.x, 0.0, center.z + ext.z});
    int x0 = std::max(0, lo.x), x1 = std::min(width_ - 1, hi.x);
    int z0 = std::max(0, lo.z), z1 = std::min(height_ - 1, hi.z);

    float rad = float(cellSize_ * 0.25);
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            if (!isWalkable(gx, gz) && cost > 0)
                continue;
            Vec3 d = rotateVec(invQ, gridToWorld({gx, gz}, center.y) - center);
            if (std::abs(d.x) <= half.x + rad && std::abs(d.z) <= half.z + rad)
                setCost(gx, gz, cost);
        }
    }
}

NavCell NavGrid::worldToGrid(Vec3 pos) const {
    return {int(std::floor((pos.x - originX_) / cellSize_)),
            int(std::floor((pos.z - originZ_) / cellSize_))};
}

Vec3 NavGrid::gridToWorld(NavCell cell, double y) const {
    return {originX_ + (double(cell.x) + 0.5) * cellSize_, y,
            originZ_ + (double(cell.z) + 0.5) * cellSize_};
}

std::optional<NavCell> NavGrid::nearestWalkable(NavCell seed, int maxRadius) const {
    int cx = std::clamp(seed.x, 0, std::max(0, width_ - 1));
    int cz = std::clamp(seed.z, 0, std::max(0, height_ - 1));
    if (isWalkable(cx, cz))
        return NavCell{cx, cz};

    std::optional<NavCell> best;
    int bestDist2 = std::numeric_limits<int>::max();
    for (int r = 1; r <= maxRadius; ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dz) != r)
                    continue;
                int nx = cx + dx, nz = cz + dz;
                if (!isWalkable(nx, nz))
                    continue;
                int d2 = dx * dx + dz * dz;
                if (d2 < bestDist2) {
                    bestDist2 = d2;
                    best = NavCell{nx, nz};
                }
            }
        }
        if (best)
            return best;
    }
    return {};
}

bool NavGrid::hasLineOfSight(NavCell a, NavCell b, std::uint8_t maxAllowedCost) const {
    if (!isWalkable(a.x, a.z) || !isWalkable(b.x, b.z))
        return false;
    auto okCell = [&](int x, int z) {
        std::uint8_t c = costAt(x, z);
        return c > 0u && c <= maxAllowedCost;
    };
    int x0 = a.x, z0 = a.z, x1 = b.x, z1 = b.z;
    int dx = std::abs(x1 - x0), dz = std::abs(z1 - z0);
    int sx = x0 < x1 ? 1 : -1;
    int sz = z0 < z1 ? 1 : -1;
    int err = dx - dz;
    int x = x0, z = z0;

    while (true) {
        if (!okCell(x, z))
            return false;
        if (x == x1 && z == z1)
            return true;
        int e2 = err * 2;
        bool stepX = e2 > -dz;
        bool stepZ = e2 < dx;
        if (stepX && stepZ) {
            // Supercover corner guard: both orthogonal neighbors must be clear
            if (!okCell(x + sx, z) || !okCell(x, z + sz))
                return false;
            x += sx;
            z += sz;
            err += dx - dz;
        } else if (stepX) {
            x += sx;
            err -= dz;
        } else if (stepZ) {
            z += sz;
            err += dx;
        }
    }
}

NavPath NavGrid::findPath(Vec3 startPos, Vec3 goalPos, const NavQuery &q) const {
    NavPath out;
    if (width_ <= 0 || height_ <= 0)
        return out;

    auto startOpt = nearestWalkable(worldToGrid(startPos), q.snapRadius);
    auto goalOpt = nearestWalkable(worldToGrid(goalPos), q.snapRadius);
    if (!startOpt || !goalOpt)
        return out;

    NavCell start = *startOpt;
    NavCell goal = *goalOpt;
    if (start == goal) {
        out.found = true;
        out.cells.push_back(start);
        out.waypoints.push_back(gridToWorld(goal, q.waypointY));
        return out;
    }

    const int total = width_ * height_;
    const int startIdx = index(start.x, start.z);
    const int goalIdx = index(goal.x, goal.z);

    auto heuristic = [&](int x, int z) -> int {
        int dx = std::abs(x - goal.x), dz = std::abs(z - goal.z);
        if (q.allowDiagonal)
            return 10 * (dx + dz) - 6 * std::min(dx, dz); // Exact integer octile distance
        return 10 * (dx + dz);
    };

    struct Node {
        int f, h, idx;
        bool operator>(const Node &o) const {
            if (f != o.f) return f > o.f;
            if (h != o.h) return h > o.h;
            return idx > o.idx; // Strict deterministic tie-breaker
        }
    };

    constexpr int kInf = std::numeric_limits<int>::max() / 4;
    std::vector<int> gScore(std::size_t(total), kInf);
    std::vector<int> cameFrom(std::size_t(total), -1);
    std::vector<std::uint8_t> closed(std::size_t(total), 0u);
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;

    gScore[std::size_t(startIdx)] = 0;
    int h0 = heuristic(start.x, start.z);
    open.push({h0, h0, startIdx});

    static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static constexpr int kStep[8] = {10, 10, 10, 10, 14, 14, 14, 14};
    const int dirCount = q.allowDiagonal ? 8 : 4;

    while (!open.empty()) {
        Node cur = open.top();
        open.pop();
        if (closed[std::size_t(cur.idx)])
            continue;
        closed[std::size_t(cur.idx)] = 1u;
        if (cur.idx == goalIdx) {
            out.found = true;
            out.totalCost = gScore[std::size_t(goalIdx)];
            break;
        }
        int cx = cur.idx % width_;
        int cz = cur.idx / width_;
        int cg = gScore[std::size_t(cur.idx)];

        for (int d = 0; d < dirCount; ++d) {
            int nx = cx + kDx[d], nz = cz + kDz[d];
            if (!inBounds(nx, nz))
                continue;
            std::uint8_t cellCost = costs_[std::size_t(index(nx, nz))];
            if (cellCost == 0u)
                continue;
            // Strict corner-cutting prevention on diagonal moves
            if (d >= 4 && (!isWalkable(cx + kDx[d], cz) || !isWalkable(cx, cz + kDz[d])))
                continue;
            int nIdx = index(nx, nz);
            if (closed[std::size_t(nIdx)])
                continue;
            int ng = cg + kStep[d] * int(cellCost);
            if (ng < gScore[std::size_t(nIdx)]) {
                gScore[std::size_t(nIdx)] = ng;
                cameFrom[std::size_t(nIdx)] = cur.idx;
                int nh = heuristic(nx, nz);
                open.push({ng + nh, nh, nIdx});
            }
        }
    }

    if (!out.found)
        return out;

    for (int cur = goalIdx; cur != -1; cur = cameFrom[std::size_t(cur)])
        out.cells.push_back({cur % width_, cur / width_});
    std::reverse(out.cells.begin(), out.cells.end());

    if (!q.smooth || out.cells.size() <= 2) {
        out.waypoints.reserve(out.cells.size());
        for (const auto &c : out.cells)
            out.waypoints.push_back(gridToWorld(c, q.waypointY));
        return out;
    }

    // Greedy line-of-sight string-pulling (never crosses blocked or higher-cost cells)
    std::size_t anchor = 0;
    out.waypoints.push_back(gridToWorld(out.cells[0], q.waypointY));
    while (anchor + 1 < out.cells.size()) {
        std::size_t farthest = anchor + 1;
        std::uint8_t segMaxCost = costAt(out.cells[anchor].x, out.cells[anchor].z);
        for (std::size_t test = anchor + 1; test < out.cells.size(); ++test) {
            segMaxCost = std::max(segMaxCost, costAt(out.cells[test].x, out.cells[test].z));
            if (hasLineOfSight(out.cells[anchor], out.cells[test], segMaxCost))
                farthest = test;
        }
        out.waypoints.push_back(gridToWorld(out.cells[farthest], q.waypointY));
        anchor = farthest;
    }
    return out;
}

} // namespace sos
