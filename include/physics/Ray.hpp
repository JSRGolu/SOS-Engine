#pragma once
#include "core/Math.hpp"
namespace sos {
class Entity;
struct Ray {
    Vec3 origin, direction;
};
struct RayHit {
    Entity *entity = nullptr;
    Vec3 point, normal;
    double distance = 0;
};
struct SweepHit {
    Entity *entity = nullptr; // nullptr if hit streamed procedural terrain
    Vec3 point, normal;
    double distance = 0;
    bool startedInside = false;
};
} // namespace sos
