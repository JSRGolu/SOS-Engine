#pragma once
#include "core/Math.hpp"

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
};

} // namespace sos
