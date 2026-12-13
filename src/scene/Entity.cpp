#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
namespace sos {
Scene &Behavior::scene() const { return entity().scene(); }
void Entity::destroy() { parent.destroySubtree(*this); }
void Entity::setParent(std::uint64_t newParentId) { parent.reparent(*this, newParentId); }
RigidBody Entity::shape() const {
    RigidBody b;
    bool hasRot = parentEntity != 0 || transform.orientation.has_value() ||
                  transform.rotation.x != 0.0 || transform.rotation.y != 0.0 ||
                  transform.rotation.z != 0.0;
    if (hasRot) {
        WorldTransform wt = parent.worldTransform(*this, false);
        b.position = wt.position;
        Vec3 u0 = unit(wt.col0, {1, 0, 0});
        Vec3 u1 = unit(wt.col1 - u0 * dot(wt.col1, u0), {0, 1, 0});
        Vec3 u2 = cross(u0, u1);
        b.orientation = Quat::fromBasis(u0, u1, u2);
    } else {
        b.position = transform.position;
        b.orientation = Quat::identity();
    }
    b.inverseMass = 0;
    if (collider) {
        b.shape = collider->shape;
        b.radius = collider->radius;
        b.segment = collider->segment;
        b.half = collider->half;
    }
    if (body) {
        b.velocity = body->velocity;
        b.inverseMass = body->inverseMass;
        b.friction = body->friction;
        b.restitution = body->restitution;
    }
    return b;
}
} // namespace sos
