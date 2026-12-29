#pragma once
#include "core/Math.hpp"
#include <cstdint>

namespace sos {

enum class MotionType : std::uint8_t { Static = 0, Kinematic, Dynamic };

/// RigidBody physics properties backed by Jolt Physics.
struct RigidBodyComponent {
    Vec3 velocity{};
    double inverseMass = 1.0;
    double gravity = 1.0;
    double friction = 0.55;
    double restitution = 0.0;
    bool grounded = false;
    MotionType motion = MotionType::Dynamic;
    float mass = 1.0f;
    float linearDamping = 0.05f;
    float angularDamping = 0.05f;
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;
    std::uint32_t joltBodyId = 0xFFFFFFFFu;
};

} // namespace sos
