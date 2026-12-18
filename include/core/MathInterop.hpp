#pragma once
#include "core/Math.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace sos {

inline glm::vec3 toGlmVec3(Vec3 v) { return v; }
inline glm::dvec3 toGlmDVec3(Vec3 v) { return glm::dvec3(v); }
inline Vec3 fromGlmVec3(glm::vec3 v) { return v; }
inline Vec3 fromGlmDVec3(glm::dvec3 v) { return glm::vec3(v); }

inline glm::quat toGlmQuat(Quat q) { return q; }
inline Quat fromGlmQuat(glm::quat q) { return q; }

} // namespace sos
