#pragma once
#include "render/DebugDraw.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Renderer/DebugRendererSimple.h>

namespace sos {

/// Bridges Jolt Physics wireframe debug output into sos::DebugDraw.
class JoltDebugDraw final : public JPH::DebugRendererSimple {
  public:
    explicit JoltDebugDraw(DebugDraw &target) : target_(target) {}

    void DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor) override;
    void DrawText3D(JPH::RVec3Arg inPosition, const JPH::string_view &inString,
                    JPH::ColorArg inColor, float inHeight) override;

  private:
    DebugDraw &target_;
};

} // namespace sos
