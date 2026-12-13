#pragma once
#include "core/Math.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
namespace sos {
/// Double-precision world translation plus 3x3 linear basis (rotation + scale columns).
/// Handles arbitrarily nested parent-child rotations and non-uniform scales without Euler drift.
struct WorldTransform {
    Vec3 position{};
    Vec3 col0{1, 0, 0}, col1{0, 1, 0}, col2{0, 0, 1};

    Vec3 transformPoint(Vec3 local) const {
        return position + col0 * local.x + col1 * local.y + col2 * local.z;
    }
    Vec3 transformVector(Vec3 v) const { return col0 * v.x + col1 * v.y + col2 * v.z; }
    double determinant() const { return dot(col0, cross(col1, col2)); }
    double maxAxisScale() const { return std::max({length(col0), length(col1), length(col2)}); }
    Mat4 toMat4() const { return Mat4::fromColumns(col0, col1, col2, position); }
    static WorldTransform compose(const WorldTransform &parent, const WorldTransform &local) {
        return {parent.transformPoint(local.position), parent.transformVector(local.col0),
                parent.transformVector(local.col1), parent.transformVector(local.col2)};
    }
};

/// Euler angles in radians (pitch about X, heading about Y, roll about local Z), or an optional
/// quaternion orientation (used by glTF/animated hierarchies for gimbal-lock-free SLERP).
struct TransformComponent {
    Vec3 position{}, rotation{}, scale{1, 1, 1};
    std::optional<Quat> orientation; // When set, overrides Euler `rotation` in toWorld().
    // Previous fixed-step state used for smooth rendering between 60 Hz simulation ticks.
    Vec3 previousPosition{}, previousRotation{};
    std::optional<Quat> previousOrientation;
    bool hasPrevious = false;
    void snapshot() {
        previousPosition = position;
        previousRotation = rotation;
        previousOrientation = orientation;
        hasPrevious = true;
    }
    TransformComponent interpolated(double alpha) const {
        if (!hasPrevious)
            return *this;
        double t = std::clamp(alpha, 0., 1.);
        TransformComponent out = *this;
        out.position = previousPosition + (position - previousPosition) * t;
        if (orientation && previousOrientation) {
            out.orientation = Quat::slerp(*previousOrientation, *orientation, t);
        } else {
            out.rotation = {
                previousRotation.x + std::remainder(rotation.x - previousRotation.x, 2 * pi) * t,
                previousRotation.y + std::remainder(rotation.y - previousRotation.y, 2 * pi) * t,
                previousRotation.z + std::remainder(rotation.z - previousRotation.z, 2 * pi) * t,
            };
        }
        return out;
    }
    Vec3 forward() const;
    Vec3 right() const;
    WorldTransform toWorld() const {
        if (orientation) {
            Vec3 c0, c1, c2;
            Quat::normalize(*orientation).toBasis(c0, c1, c2);
            return {position, c0 * scale.x, c1 * scale.y, c2 * scale.z};
        }
        auto r = right(), f = forward(), u = cross(r, f);
        return {position, r * scale.x, u * scale.y, f * (-scale.z)};
    }
};
} // namespace sos
