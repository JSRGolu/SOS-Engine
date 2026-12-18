#pragma once
#include "core/Math.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace sos {

/// World translation plus 3x3 linear basis (rotation + scale columns).
/// Handles arbitrarily nested parent-child rotations and non-uniform scales without Euler drift.
struct WorldTransform {
    Vec3 position{0.f, 0.f, 0.f};
    Vec3 col0{1.f, 0.f, 0.f}, col1{0.f, 1.f, 0.f}, col2{0.f, 0.f, 1.f};

    Vec3 transformPoint(Vec3 local) const {
        return position + col0 * local.x + col1 * local.y + col2 * local.z;
    }
    Vec3 transformVector(Vec3 v) const { return col0 * v.x + col1 * v.y + col2 * v.z; }
    float determinant() const { return dot(col0, cross(col1, col2)); }
    float maxAxisScale() const { return std::max({length(col0), length(col1), length(col2)}); }
    Mat4 toMat4() const { return mat4FromColumns(col0, col1, col2, position); }
    static WorldTransform compose(const WorldTransform &parent, const WorldTransform &local) {
        return {parent.transformPoint(local.position), parent.transformVector(local.col0),
                parent.transformVector(local.col1), parent.transformVector(local.col2)};
    }
};

/// Euler angles in radians (pitch about X, heading about Y, roll about local Z), or an optional
/// quaternion orientation (used by glTF/animated hierarchies for gimbal-lock-free SLERP).
struct TransformComponent {
    Vec3 position{0.f, 0.f, 0.f}, rotation{0.f, 0.f, 0.f}, scale{1.f, 1.f, 1.f};
    std::optional<Quat> orientation; // When set, overrides Euler `rotation` in toWorld().
    // Previous fixed-step state used for smooth rendering between 60 Hz simulation ticks.
    Vec3 previousPosition{0.f, 0.f, 0.f}, previousRotation{0.f, 0.f, 0.f};
    std::optional<Quat> previousOrientation;
    bool hasPrevious = false;
    // Cached world matrix and dirty state for EnTT hierarchy propagation.
    Mat4 worldMatrix{1.0f};
    std::uint64_t worldVersion = 0;
    std::uint64_t cachedParentVersion = 0;
    bool dirty = true;

    void snapshot() {
        previousPosition = position;
        previousRotation = rotation;
        previousOrientation = orientation;
        hasPrevious = true;
    }
    TransformComponent interpolated(double alpha) const {
        if (!hasPrevious)
            return *this;
        const float t = std::clamp(float(alpha), 0.f, 1.f);
        TransformComponent out = *this;
        out.position = previousPosition + (position - previousPosition) * t;
        if (orientation && previousOrientation) {
            out.orientation = slerp(*previousOrientation, *orientation, t);
        } else {
            const float twoPi = float(2.0 * pi);
            out.rotation = {
                previousRotation.x + std::remainder(rotation.x - previousRotation.x, twoPi) * t,
                previousRotation.y + std::remainder(rotation.y - previousRotation.y, twoPi) * t,
                previousRotation.z + std::remainder(rotation.z - previousRotation.z, twoPi) * t,
            };
        }
        return out;
    }
    Vec3 forward() const;
    Vec3 right() const;
    WorldTransform toWorld() const {
        if (orientation) {
            const glm::mat3 m = glm::mat3_cast(glm::normalize(*orientation));
            return {position, m[0] * scale.x, m[1] * scale.y, m[2] * scale.z};
        }
        const auto r = right(), f = forward(), u = cross(r, f);
        return {position, r * scale.x, u * scale.y, f * (-scale.z)};
    }
};

} // namespace sos
