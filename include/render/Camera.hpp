#pragma once
#include "core/Math.hpp"
namespace sos {
/// Double-precision viewpoint and orthonormal look basis shared by input and rendering.
class Camera {
  public:
    Vec3 position{};
    double yaw = -.55, pitch = .04;
    Vec3 forward() const;
    Vec3 right() const;
    void look(double dx, double dy);
};
} // namespace sos
