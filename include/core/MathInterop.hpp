#pragma once
#include "core/Math.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace sos {

inline glm::vec3 toGlmVec3(Vec3 v) { return {float(v.x), float(v.y), float(v.z)}; }
inline glm::dvec3 toGlmDVec3(Vec3 v) { return {v.x, v.y, v.z}; }
inline Vec3 fromGlmVec3(glm::vec3 v) { return {double(v.x), double(v.y), double(v.z)}; }
inline Vec3 fromGlmDVec3(glm::dvec3 v) { return {v.x, v.y, v.z}; }

inline glm::quat toGlmQuat(Quat q) { return glm::quat(float(q.w), float(q.x), float(q.y), float(q.z)); }
inline Quat fromGlmQuat(glm::quat q) { return {double(q.x), double(q.y), double(q.z), double(q.w)}; }

} // namespace sos
