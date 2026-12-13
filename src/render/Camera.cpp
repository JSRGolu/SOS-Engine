#include "render/Camera.hpp"
namespace sos {
Vec3 Camera::forward() const {
    return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
}
Vec3 Camera::right() const {
    return {std::cos(yaw), 0, std::sin(yaw)};
}
void Camera::look(double dx, double dy) {
    // Rotation about world Y changes heading; pitch never reaches the vertical singularity.
    constexpr double radiansPerPixel = 0.0018;
    yaw = std::remainder(yaw + dx * radiansPerPixel, 2 * pi);
    pitch = std::clamp(pitch - dy * radiansPerPixel, -89 * pi / 180, 89 * pi / 180);
}
} // namespace sos
