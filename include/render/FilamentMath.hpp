#pragma once
#include "core/Math.hpp"
#include "scene/TransformComponent.hpp"
#include <math/mat3.h>
#include <math/mat4.h>
#include <math/quat.h>
#include <math/vec3.h>
#include <math/vec4.h>

namespace sos {

inline filament::math::float3 toFil(const Vec3 &v) {
    return {v.x, v.y, v.z};
}

inline filament::math::float4 toFil(const Vec4 &v) {
    return {v.x, v.y, v.z, v.w};
}

inline filament::math::quatf toFil(const Quat &q) {
    return {q.w, q.x, q.y, q.z};
}

inline filament::math::mat4f toFil(const Mat4 &m) {
    filament::math::mat4f out;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out[c][r] = m[c][r];
    return out;
}

inline filament::math::mat4f toFilMat4(const WorldTransform &wt) {
    return filament::math::mat4f{
        filament::math::float4{wt.col0.x, wt.col0.y, wt.col0.z, 0.0f},
        filament::math::float4{wt.col1.x, wt.col1.y, wt.col1.z, 0.0f},
        filament::math::float4{wt.col2.x, wt.col2.y, wt.col2.z, 0.0f},
        filament::math::float4{wt.position.x, wt.position.y, wt.position.z, 1.0f}};
}

} // namespace sos
