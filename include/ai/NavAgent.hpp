#pragma once
#include "ai/NavGrid.hpp"
#include "scene/Behavior.hpp"
#include <cstdint>
#include <span>
#include <vector>

namespace sos {

/// Pure waypoint-following & crowd-separation steering helper (headless SosCore).
class NavAgent {
    NavPath path_;
    std::size_t cursor_ = 0;

  public:
    double speed = 5.0;
    double arrivalRadius = 0.35;
    double slowdownRadius = 1.25;
    double separationRadius = 1.15;
    double separationWeight = 2.6;

    void setPath(NavPath path);
    void clear();
    bool hasPath() const { return path_.found && !path_.waypoints.empty(); }
    bool arrived() const { return !hasPath() || cursor_ >= path_.waypoints.size(); }
    const NavPath &path() const { return path_; }
    std::size_t currentWaypointIndex() const { return cursor_; }

    /// Advances waypoint progress and returns desired horizontal XZ velocity.
    Vec3 computeVelocity(Vec3 position, std::span<const Vec3> neighbors = {});
};

/// Attachable Behavior driving an Entity along a NavGrid path with optional crowd separation.
class NavAgentBehavior final : public Behavior {
    const NavGrid *grid_ = nullptr;
    NavAgent agent_;
    NavQuery query_{};

  public:
    double turnSpeed = 10.0;
    bool rotateToVelocity = true;
    std::vector<std::uint64_t> siblingIds;

    NavAgentBehavior(const NavGrid *grid, double speed = 5.0, NavQuery query = {});

    void setGrid(const NavGrid *grid) { grid_ = grid; }
    bool setDestination(Vec3 goal);
    void stop() { agent_.clear(); }
    bool arrived() const { return agent_.arrived(); }
    const NavPath &path() const { return agent_.path(); }
    NavAgent &agent() { return agent_; }
    const NavAgent &agent() const { return agent_; }

    void onFixedUpdate(double dt) override;
};

} // namespace sos
