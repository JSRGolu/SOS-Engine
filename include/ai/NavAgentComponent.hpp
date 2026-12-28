#pragma once
#include "core/Math.hpp"
#include <cstdint>

namespace sos {

/// Autonomous 3D navigation agent driven by Recast & Detour dtCrowd.
struct NavAgentComponent {
    float radius = 0.5f;
    float height = 2.0f;
    float maxSpeed = 3.5f;
    float maxAcceleration = 8.0f;
    float stoppingDistance = 0.25f;
    bool autoBrake = true;
    Vec3 target{0.f, 0.f, 0.f};
    bool hasTarget = false;
    int crowdAgentIdx = -1;
    std::uint64_t boundNavMeshId = 0; // detects rebake/new NavMesh cleanly!
    Vec3 lastRequestedTarget{0.f, 0.f, 0.f};
    bool hasRequestedTarget = false;
    bool arrived = false;

    void setDestination(const Vec3 &dst) {
        if (!hasTarget || length(dst - target) > 1e-3f)
            arrived = false;
        target = dst;
        hasTarget = true;
    }
    void stop() { hasTarget = false; }
};

} // namespace sos
