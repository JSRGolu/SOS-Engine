#pragma once
#include "core/Math.hpp"
#include <cstdint>

namespace sos {

enum class Shape { Box, Sphere, Capsule, ConvexHull, Mesh };

/// Common collision layer bitmask presets (games may define additional bits 1u << 7..31).
namespace PhysicsLayer {
inline constexpr std::uint32_t None = 0u;
inline constexpr std::uint32_t Default = 1u << 0;
inline constexpr std::uint32_t World = 1u << 1;
inline constexpr std::uint32_t Player = 1u << 2;
inline constexpr std::uint32_t Enemy = 1u << 3;
inline constexpr std::uint32_t Projectile = 1u << 4;
inline constexpr std::uint32_t Trigger = 1u << 5;
inline constexpr std::uint32_t CameraBlock = 1u << 6;
inline constexpr std::uint32_t All = 0xFFFFFFFFu;
} // namespace PhysicsLayer

/// Box half extents (oriented by entity transform), sphere radius, upright capsule, convex hull, or mesh.
struct ColliderComponent {
    Shape shape = Shape::Box;
    Vec3 half{.5f, .5f, .5f};
    double radius = .5, segment = 0;
    bool isTrigger = false;
    std::uint32_t layer = PhysicsLayer::Default;
    std::uint32_t mask = PhysicsLayer::All;
    Vec3 offset{0.f, 0.f, 0.f};

    bool collidesWith(const ColliderComponent &other) const {
        return (layer & other.mask) != 0u && (other.layer & mask) != 0u;
    }
};

} // namespace sos
