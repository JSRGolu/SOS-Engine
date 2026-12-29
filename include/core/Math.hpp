#pragma once
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace sos {

inline constexpr double pi = 3.14159265358979323846;

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using DVec3 = glm::dvec3;
using Vec4 = glm::vec4;
using Quat = glm::quat;
using Mat4 = glm::mat4;

inline float dot(Vec2 a, Vec2 b) { return glm::dot(a, b); }
inline float dot(Vec3 a, Vec3 b) { return glm::dot(a, b); }
inline double dot(DVec3 a, DVec3 b) { return glm::dot(a, b); }
inline Vec3 cross(Vec3 a, Vec3 b) { return glm::cross(a, b); }
inline float length(Vec2 v) { return glm::length(v); }
inline float length(Vec3 v) { return glm::length(v); }
inline double length(DVec3 v) { return glm::length(v); }

inline Vec3 unit(Vec3 v, Vec3 fallback = {0.f, 1.f, 0.f}) {
    const float l = glm::length(v);
    return l > 1e-6f ? v / l : fallback;
}

inline DVec3 unitD(DVec3 v, DVec3 fallback = {0.0, 1.0, 0.0}) {
    const double l = glm::length(v);
    return l > 1e-12 ? v / l : fallback;
}

inline double smooth(double lo, double hi, double v) {
    if (std::abs(hi - lo) <= 1e-12)
        return v < lo ? 0.0 : 1.0;
    const double t = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

inline float smooth(float lo, float hi, float v) {
    if (std::abs(hi - lo) <= 1e-7f)
        return v < lo ? 0.0f : 1.0f;
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline double smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

inline float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Box {
    Vec3 center{0.f, 0.f, 0.f}, half{0.f, 0.f, 0.f};
    bool operator==(const Box &) const = default;
};

inline Quat safeNormalize(Quat q) {
    if (!std::isfinite(q.w) || !std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z))
        return Quat{1.f, 0.f, 0.f, 0.f};
    const float lenSq = glm::dot(q, q);
    if (!std::isfinite(lenSq) || lenSq < 1e-12f)
        return Quat{1.f, 0.f, 0.f, 0.f};
    return glm::normalize(q);
}

inline Quat eulerToQuat(Vec3 eulerRad) { return glm::quat(eulerRad); }

inline Vec3 quatToEuler(Quat q) { return glm::eulerAngles(safeNormalize(q)); }

inline Quat quatFromAxisAngle(Vec3 axis, float radians) {
    const float l = glm::length(axis);
    if (l < 1e-6f)
        return Quat{1.f, 0.f, 0.f, 0.f};
    return glm::angleAxis(radians, axis / l);
}

inline Quat slerp(Quat a, Quat b, float t) {
    const float clampedT = std::isfinite(t) ? std::clamp(t, 0.f, 1.f) : 0.f;
    return glm::slerp(safeNormalize(a), safeNormalize(b), clampedT);
}

inline Vec3 rotateVec(Quat q, Vec3 v) { return q * v; }

inline Mat4 mat4FromColumns(Vec3 c0, Vec3 c1, Vec3 c2, Vec3 pos) {
    return Mat4{Vec4{c0, 0.f}, Vec4{c1, 0.f}, Vec4{c2, 0.f}, Vec4{pos, 1.f}};
}

inline Vec3 transformPoint(const Mat4 &m, Vec3 p) { return Vec3(m * Vec4{p, 1.f}); }

inline Vec3 transformVector(const Mat4 &m, Vec3 v) { return Vec3(m * Vec4{v, 0.f}); }

inline Mat4 inverseAffine(const Mat4 &m) { return glm::inverse(m); }

inline void mat4ToFloat(const Mat4 &m, float dst[16]) {
    const float *src = glm::value_ptr(m);
    for (int i = 0; i < 16; ++i)
        dst[i] = src[i];
}

} // namespace sos
