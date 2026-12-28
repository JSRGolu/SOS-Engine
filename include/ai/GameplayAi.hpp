#pragma once
#include "ai/NavAgentComponent.hpp"
#include "core/Math.hpp"
#include "physics/JoltWorld.hpp"
#include "physics/Ray.hpp"
#include "scene/ColliderComponent.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sos::ai {

/// Lightweight header-only finite state machine keyed by an enum type.
template <typename StateEnum> class FiniteStateMachine {
  public:
    using EnterFn = std::function<void()>;
    using UpdateFn = std::function<void(double)>;
    using ExitFn = std::function<void()>;

    struct StateCallbacks {
        EnterFn onEnter;
        UpdateFn onUpdate;
        ExitFn onExit;
    };

    explicit FiniteStateMachine(StateEnum initialState)
        : current_(initialState), previous_(initialState) {}

    void bind(StateEnum state, EnterFn onEnter, UpdateFn onUpdate = {}, ExitFn onExit = {}) {
        states_[state] = StateCallbacks{std::move(onEnter), std::move(onUpdate), std::move(onExit)};
    }

    void start() {
        if (started_)
            return;
        started_ = true;
        timeInState_ = 0.0;
        if (auto it = states_.find(current_); it != states_.end() && it->second.onEnter)
            it->second.onEnter();
    }

    bool transitionTo(StateEnum next) {
        if (started_ && next == current_)
            return false;
        if (started_) {
            if (auto it = states_.find(current_); it != states_.end() && it->second.onExit)
                it->second.onExit();
        }
        previous_ = current_;
        current_ = next;
        timeInState_ = 0.0;
        started_ = true;
        if (auto it = states_.find(current_); it != states_.end() && it->second.onEnter)
            it->second.onEnter();
        return true;
    }

    void update(double dt) {
        if (!started_)
            start();
        if (dt > 0.0)
            timeInState_ += dt;
        if (auto it = states_.find(current_); it != states_.end() && it->second.onUpdate)
            it->second.onUpdate(dt);
    }

    StateEnum currentState() const { return current_; }
    StateEnum previousState() const { return previous_; }
    double timeInState() const { return timeInState_; }

  private:
    StateEnum current_{};
    StateEnum previous_{};
    double timeInState_ = 0.0;
    bool started_ = false;
    std::unordered_map<StateEnum, StateCallbacks> states_;
};

/// Stateless spatial perception queries (line-of-sight via JoltWorld + hearing radius).
struct AiPerception {
    static bool hasLineOfSight(const Scene &scene, const Vec3 &eyePos, const Vec3 &targetPos,
                               std::uint64_t selfEntityId = 0, std::uint64_t targetEntityId = 0,
                               float maxRange = 30.f, float fovCosHalfAngle = -1.f,
                               const Vec3 &forward = {0.f, 0.f, 1.f},
                               std::uint32_t layerMask = PhysicsLayer::All) {
        const Vec3 delta = targetPos - eyePos;
        const float dist = length(delta);
        if (!std::isfinite(dist) || dist > maxRange)
            return false;
        if (dist <= 1e-4f)
            return true;

        const Vec3 dir = delta / dist;
        if (fovCosHalfAngle > -1.0f) {
            const float fwdLen = length(forward);
            if (fwdLen > 1e-6f) {
                const Vec3 fwdNorm = forward / fwdLen;
                if (dot(fwdNorm, dir) < fovCosHalfAngle)
                    return false;
            }
        }

        if (!scene.physics)
            return true;

        const auto hit = scene.physics->raycast(scene, Ray{eyePos, dir}, double(dist), layerMask,
                                                selfEntityId);
        if (!hit)
            return true;
        if (targetEntityId != 0 && hit->entity == targetEntityId)
            return true;
        return hit->distance >= double(dist) - 0.05;
    }

    static bool canHear(const Vec3 &listenerPos, const Vec3 &soundPos, float radius) {
        if (!std::isfinite(radius) || radius < 0.f)
            return false;
        const Vec3 d = soundPos - listenerPos;
        return dot(d, d) <= radius * radius;
    }
};

enum class PatrolMode : std::uint8_t { Loop = 0, PingPong };

/// Reusable waypoint patrol helper driving NavAgentComponent::setDestination() & arrival wait timers.
struct WaypointPatrol {
    std::vector<Vec3> waypoints;
    PatrolMode mode = PatrolMode::Loop;
    float waitTimeSec = 0.5f;
    std::size_t currentIndex = 0;
    int direction = 1;
    float waitRemaining = 0.f;
    bool waiting = false;
    bool started = false;

    void reset() {
        currentIndex = 0;
        direction = 1;
        waitRemaining = 0.f;
        waiting = false;
        started = false;
    }

    void update(double dt, NavAgentComponent &agent) {
        if (waypoints.empty())
            return;
        if (currentIndex >= waypoints.size())
            currentIndex = 0;

        if (!started) {
            started = true;
            waiting = false;
            agent.setDestination(waypoints[currentIndex]);
            return;
        }

        if (waiting) {
            waitRemaining -= float(std::max(0.0, dt));
            if (waitRemaining <= 0.f) {
                waiting = false;
                advanceIndex();
                agent.setDestination(waypoints[currentIndex]);
            }
            return;
        }

        if (agent.arrived) {
            if (waypoints.size() == 1)
                return;
            if (waitTimeSec > 0.f) {
                waiting = true;
                waitRemaining = waitTimeSec;
            } else {
                advanceIndex();
                agent.setDestination(waypoints[currentIndex]);
            }
        } else if (!agent.hasTarget) {
            agent.setDestination(waypoints[currentIndex]);
        }
    }

  private:
    void advanceIndex() {
        if (waypoints.size() <= 1) {
            currentIndex = 0;
            return;
        }
        if (mode == PatrolMode::Loop) {
            currentIndex = (currentIndex + 1) % waypoints.size();
        } else {
            if (direction >= 0) {
                if (currentIndex + 1 >= waypoints.size()) {
                    direction = -1;
                    currentIndex = waypoints.size() - 2;
                } else {
                    ++currentIndex;
                }
            } else {
                if (currentIndex == 0) {
                    direction = 1;
                    currentIndex = 1;
                } else {
                    --currentIndex;
                }
            }
        }
    }
};

} // namespace sos::ai
