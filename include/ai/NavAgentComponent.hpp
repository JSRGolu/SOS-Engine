#pragma once
#include "core/Math.hpp"

namespace sos {

/// Autonomous 3D navigation agent driven by Recast & Detour dtCrowd.
struct NavAgentComponent {
    float radius = 0.5f;
    float height = 2.0f;
    float maxSpeed = 3.5f;
    float maxAcceleration = 8.0f;
    Vec3 target{0.f, 0.f, 0.f};
    bool hasTarget = false;
    int crowdAgentIdx = -1;

    void setDestination(const Vec3 &dst) {
        target = dst;
        hasTarget = true;
    }
    void stop() { hasTarget = false; }
};

} // namespace sos
