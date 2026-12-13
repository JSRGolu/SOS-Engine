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

    Vec3 desired = dist > 1e-6 ? toTarget * (desiredSpeed / dist) : Vec3{};

    // Smooth inverse-distance local separation from sibling agents
    if (!neighbors.empty() && separationRadius > 1e-4 && separationWeight > 0.0) {
        Vec3 sep{};
        for (const Vec3 &other : neighbors) {
            Vec3 away = position - other;
            away.y = 0.0;
            double d = length(away);
            if (d > 1e-4 && d < separationRadius) {
                double factor = (separationRadius - d) / separationRadius;
                sep += away * (factor / d);
            }
        }
        desired += sep * separationWeight;
        double mag = length(desired);
        if (mag > speed * 1.15)
            desired = desired * ((speed * 1.15) / mag);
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
    Vec3 pos = entity().transform.position;
    std::vector<Vec3> neighbors;
    if (!siblingIds.empty()) {
        neighbors.reserve(siblingIds.size());
        for (auto id : siblingIds) {
            if (id == entity().id)
                continue;
            if (Entity *sib = scene().find(id))
                neighbors.push_back(sib->transform.position);
        }
    }
    Vec3 vel = agent_.computeVelocity(pos, neighbors);
    if (entity().body) {
        double gain = 1.0 - std::exp(-dt * 14.0);
        entity().body->velocity.x += (vel.x - entity().body->velocity.x) * gain;
        entity().body->velocity.z += (vel.z - entity().body->velocity.z) * gain;
    } else {
        entity().transform.position.x += vel.x * dt;
        entity().transform.position.z += vel.z * dt;
    }
    if (rotateToVelocity) {
        double spd = std::hypot(vel.x, vel.z);
        if (spd > 0.2) {
            double targetYaw = std::atan2(vel.x, -vel.z);
            double diff = std::remainder(targetYaw - entity().transform.rotation.y, 2.0 * pi);
            entity().transform.rotation.y += diff * (1.0 - std::exp(-dt * turnSpeed));
        }
    }
}

} // namespace sos
