#pragma once
#include "core/Math.hpp"
#include "scene/ColliderComponent.hpp"
#include <cstdint>

namespace sos {

/// Virtual character controller backed by JPH::CharacterVirtual.
struct CharacterControllerComponent {
    float radius = 0.4f;
    float height = 1.8f; // Total capsule height
    float maxSlopeAngleDeg = 45.0f;
    float stepUpHeight = 0.35f;
    float walkSpeed = 6.0f;
    float jumpSpeed = 7.5f;
    float gravityScale = 1.0f;

    Vec3 wishVelocity{};
    Vec3 velocity{};
    bool jumpRequested = false;
    bool grounded = false;
    std::uint32_t layer = PhysicsLayer::Player;
    std::uint32_t mask = PhysicsLayer::All;
};

} // namespace sos
