#include "scene/TransformComponent.hpp"
namespace sos {
Vec3 TransformComponent::forward() const {
    return rotateVec(localRotationQuat(), Vec3{0.f, 0.f, -1.f});
}
Vec3 TransformComponent::right() const {
    return rotateVec(localRotationQuat(), Vec3{1.f, 0.f, 0.f});
}
} // namespace sos
