#pragma once
#include "core/Math.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>

#include <cmath>

namespace sos {

inline JPH::Vec3 toJph(const Vec3 &v) {
    return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z))
               ? JPH::Vec3(v.x, v.y, v.z)
               : JPH::Vec3::sZero();
}
inline JPH::RVec3 toJphR(const Vec3 &v) {
    return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z))
               ? JPH::RVec3(v.x, v.y, v.z)
               : JPH::RVec3::sZero();
}
inline Vec3 fromJph(JPH::Vec3Arg v) { return Vec3(v.GetX(), v.GetY(), v.GetZ()); }
inline Vec3 fromJphR(JPH::RVec3Arg v) {
    return Vec3(float(v.GetX()), float(v.GetY()), float(v.GetZ()));
}

inline JPH::Quat toJph(const Quat &q) {
    const float lenSq = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    if (!std::isfinite(lenSq) || lenSq < 1e-12f)
        return JPH::Quat::sIdentity();
    Quat n = glm::normalize(q);
    return JPH::Quat(n.x, n.y, n.z, n.w);
}
inline Quat fromJph(JPH::QuatArg q) { return Quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

} // namespace sos
