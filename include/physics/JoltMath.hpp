#pragma once
#include "core/Math.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>

namespace sos {

inline JPH::Vec3 toJph(const Vec3 &v) { return JPH::Vec3(v.x, v.y, v.z); }
inline JPH::RVec3 toJphR(const Vec3 &v) { return JPH::RVec3(v.x, v.y, v.z); }
inline Vec3 fromJph(JPH::Vec3Arg v) { return Vec3(v.GetX(), v.GetY(), v.GetZ()); }
inline Vec3 fromJphR(JPH::RVec3Arg v) {
    return Vec3(float(v.GetX()), float(v.GetY()), float(v.GetZ()));
}

inline JPH::Quat toJph(const Quat &q) {
    Quat n = glm::normalize(q);
    return JPH::Quat(n.x, n.y, n.z, n.w);
}
inline Quat fromJph(JPH::QuatArg q) { return Quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

} // namespace sos
