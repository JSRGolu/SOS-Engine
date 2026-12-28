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
    Vec3 extractScale() const { return {length(col0), length(col1), length(col2)}; }
    Quat extractRotation() const {
        const float sx = length(col0);
        const float sy = length(col1);
        const float sz = length(col2);
        if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) ||
            sx < 1e-6f || sy < 1e-6f || sz < 1e-6f) {
            return Quat{1.f, 0.f, 0.f, 0.f};
        }
        const Vec3 x = col0 / sx;
        Vec3 y = col1 / sy;
        y -= x * dot(x, y);
        const float yLen = length(y);
        if (!std::isfinite(yLen) || yLen < 1e-6f)
            return Quat{1.f, 0.f, 0.f, 0.f};
        y /= yLen;
        const Vec3 z = cross(x, y);
        return safeNormalize(glm::quat_cast(glm::mat3{x, y, z}));
    }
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
    Quat localRotationQuat() const {
        return orientation ? safeNormalize(*orientation) : eulerToQuat(rotation);
    }
    Vec3 forward() const;
    Vec3 right() const;
    WorldTransform toWorld() const {
        const glm::mat3 m = glm::mat3_cast(localRotationQuat());
        return {position, m[0] * scale.x, m[1] * scale.y, m[2] * scale.z};
    }
};

} // namespace sos
