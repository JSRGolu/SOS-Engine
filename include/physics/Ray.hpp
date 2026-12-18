#pragma once
#include "core/Math.hpp"
#include <cstdint>
namespace sos {
struct Ray {
    Vec3 origin{0.f, 0.f, 0.f}, direction{0.f, 0.f, -1.f};
};
struct RayHit {
    std::uint64_t entity = 0;
    Vec3 point{0.f, 0.f, 0.f}, normal{0.f, 1.f, 0.f};
    double distance = 0;
};
struct SweepHit {
    std::uint64_t entity = 0; // 0 if hit streamed procedural terrain
    Vec3 point{0.f, 0.f, 0.f}, normal{0.f, 1.f, 0.f};
    double distance = 0;
    bool startedInside = false;
};
} // namespace sos
