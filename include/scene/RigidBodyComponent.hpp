#pragma once
#include "physics/RigidBody.hpp"
namespace sos {
/// Zero inverse mass creates a kinematic body. Transform owns its position.
struct RigidBodyComponent {
    Vec3 velocity{};
    double inverseMass = 1, gravity = 1, friction = .55, restitution = 0;
    bool grounded = false;
};
} // namespace sos
