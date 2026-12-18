#include "physics/JoltDebugDraw.hpp"
#include "physics/JoltMath.hpp"

namespace sos {

void JoltDebugDraw::DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor) {
    Vec3 col{float(inColor.r) / 255.0f, float(inColor.g) / 255.0f, float(inColor.b) / 255.0f};
    float alpha = std::max(0.25f, float(inColor.a) / 255.0f);
    target_.line(fromJphR(inFrom), fromJphR(inTo), col, alpha, false);
}

void JoltDebugDraw::DrawText3D(JPH::RVec3Arg, const JPH::string_view &, JPH::ColorArg, float) {}

} // namespace sos
