#include "physics/RigidBody.hpp"
#include <cmath>

namespace sos {
RigidBody RigidBody::player(Vec3 p) {
    RigidBody b;
    b.shape = Shape::Capsule;
    b.position = p;
    b.radius = .38;
    b.segment = .52;
    b.inverseMass = 1. / 75;
    b.restitution = 0;
    return b;
}
Vec3 RigidBody::extent() const {
    if (shape != Shape::Box)
        return Vec3{radius, radius + segment, radius};
    if (isAxisAligned())
        return half;
    const glm::mat3 m = glm::mat3_cast(glm::normalize(orientation));
    const Vec3 &c0 = m[0], &c1 = m[1], &c2 = m[2];
    return {
        std::abs(c0.x) * half.x + std::abs(c1.x) * half.y + std::abs(c2.x) * half.z,
        std::abs(c0.y) * half.x + std::abs(c1.y) * half.y + std::abs(c2.y) * half.z,
        std::abs(c0.z) * half.x + std::abs(c1.z) * half.y + std::abs(c2.z) * half.z,
    };
}
} // namespace sos
