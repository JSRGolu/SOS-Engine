#pragma once
#include "core/Math.hpp"
#include <cmath>

namespace sos {
enum class Shape { Sphere, Capsule, Box };
/// Translational body with optional 3D orientation (used for OBB Box colliders).
/// A capsule's segment is its half-length excluding end caps.
struct RigidBody {
    Shape shape = Shape::Sphere;
    Vec3 position{}, velocity{}, acceleration{}, half{.55, .55, .55};
    double radius = .55, segment = 0, inverseMass = 1, restitution = .18, friction = .65,
           damping = .12;
    bool grounded = false;
    Quat orientation{1.f, 0.f, 0.f, 0.f};

    bool isAxisAligned() const {
        return std::abs(orientation.x) < 1e-7 && std::abs(orientation.y) < 1e-7 &&
               std::abs(orientation.z) < 1e-7;
    }
    static RigidBody player(Vec3 position);
    Vec3 extent() const;
};
struct Contact {
    Vec3 normal;
    double depth;
};
} // namespace sos
