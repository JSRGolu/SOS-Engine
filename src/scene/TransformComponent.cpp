#include "scene/TransformComponent.hpp"
namespace sos {
Vec3 TransformComponent::forward() const {
    return {std::sin(rotation.y) * std::cos(rotation.x), std::sin(rotation.x),
            -std::cos(rotation.y) * std::cos(rotation.x)};
}
Vec3 TransformComponent::right() const {
    Vec3 horizontal{std::cos(rotation.y), 0, std::sin(rotation.y)};
    return horizontal * std::cos(rotation.z) + cross(horizontal, forward()) * std::sin(rotation.z);
}
} // namespace sos
