#include "ai/NavAgent.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>

namespace sos {

void NavAgent::setPath(NavPath path) {
    path_ = std::move(path);
    cursor_ = 0;
}

void NavAgent::clear() {
    path_ = {};
    cursor_ = 0;
}

Vec3 NavAgent::computeVelocity(Vec3 position, std::span<const Vec3> neighbors) {
    if (arrived())
        return {};

    // Advance past reached intermediate waypoints
    while (cursor_ + 1 < path_.waypoints.size()) {
        Vec3 diff = path_.waypoints[cursor_] - position;
        diff.y = 0.0;
        if (length(diff) <= std::max(arrivalRadius, 0.45))
            ++cursor_;
        else
            break;
    }

    Vec3 target = path_.waypoints[cursor_];
    Vec3 toTarget = target - position;
    toTarget.y = 0.0;
    double dist = length(toTarget);

    if (cursor_ + 1 >= path_.waypoints.size() && dist <= arrivalRadius) {
        cursor_ = path_.waypoints.size();
        return {};
    }

    double desiredSpeed = speed;
    if (cursor_ + 1 >= path_.waypoints.size() && slowdownRadius > arrivalRadius &&
        dist < slowdownRadius) {
        desiredSpeed = speed * std::clamp(dist / slowdownRadius, 0.15, 1.0);
    }

    Vec3 desired = dist > 1e-6 ? toTarget * float(desiredSpeed / dist) : Vec3{};

    // Smooth inverse-distance local separation from sibling agents
    if (!neighbors.empty() && separationRadius > 1e-4 && separationWeight > 0.0) {
        Vec3 sep{};
        for (const Vec3 &other : neighbors) {
            Vec3 away = position - other;
            away.y = 0.0f;
            double d = length(away);
            if (d > 1e-4 && d < separationRadius) {
                double factor = (separationRadius - d) / separationRadius;
                sep += away * float(factor / d);
            }
        }
        desired += sep * float(separationWeight);
        double mag = length(desired);
        if (mag > speed * 1.15)
            desired = desired * float((speed * 1.15) / mag);
    }
    return desired;
}

NavAgentBehavior::NavAgentBehavior(const NavGrid *grid, double speed, NavQuery query)
    : grid_(grid), query_(query) {
    agent_.speed = speed;
}

bool NavAgentBehavior::setDestination(Vec3 goal) {
    if (!grid_ || !hasOwner())
        return false;
    Vec3 start = scene().worldTransform(entity(), false).position;
    NavQuery q = query_;
    q.waypointY = start.y;
    NavPath p = grid_->findPath(start, goal, q);
    if (!p.found)
        return false;
    agent_.setPath(std::move(p));
    return true;
}

void NavAgentBehavior::onFixedUpdate(double dt) {
    if (!hasOwner())
        return;
    auto self = entity();
    Vec3 pos = self.transform().position;
    std::vector<Vec3> neighbors;
    if (!siblingIds.empty()) {
        neighbors.reserve(siblingIds.size());
        for (auto id : siblingIds) {
            if (id == self.uuid())
                continue;
            if (Entity sib = scene().find(id))
                neighbors.push_back(sib.transform().position);
        }
    }
    Vec3 vel = agent_.computeVelocity(pos, neighbors);
    if (auto *rb = self.tryGet<RigidBodyComponent>()) {
        double gain = 1.0 - std::exp(-dt * 14.0);
        rb->velocity.x += float((vel.x - rb->velocity.x) * gain);
        rb->velocity.z += float((vel.z - rb->velocity.z) * gain);
    } else {
        auto &tr = self.transform();
        tr.position.x += float(vel.x * dt);
        tr.position.z += float(vel.z * dt);
    }
    if (rotateToVelocity) {
        double spd = std::hypot(vel.x, vel.z);
        if (spd > 0.2) {
            double targetYaw = std::atan2(vel.x, -vel.z);
            auto &tr = self.transform();
            double diff = std::remainder(targetYaw - tr.rotation.y, 2.0 * pi);
            tr.rotation.y += float(diff * (1.0 - std::exp(-dt * turnSpeed)));
        }
    }
}

} // namespace sos
