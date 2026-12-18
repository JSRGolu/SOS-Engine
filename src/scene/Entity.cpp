#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <glm/gtc/quaternion.hpp>

namespace sos {

Behavior *Entity::attachBehavior(std::unique_ptr<Behavior> p) {
    if (!p || !valid())
        return nullptr;
    auto *raw = p.get();
    p->ownerHandle_ = handle_;
    p->ownerScene_ = scene_;
    auto &bc = scene_->registry().get_or_emplace<BehaviorComponent>(handle_);
    bc.instances.push_back(std::move(p));
    return raw;
}

void Entity::destroy() {
    if (valid())
        scene_->destroySubtree(*this);
}

void Entity::setParent(std::uint64_t newParentId) {
    if (valid())
        scene_->reparent(*this, newParentId);
}

RigidBody Entity::shape() const {
    RigidBody b;
    const auto &tr = transform();
    const bool hasRot = parentId() != 0 || tr.orientation.has_value() ||
                        tr.rotation.x != 0.f || tr.rotation.y != 0.f || tr.rotation.z != 0.f;
    if (hasRot) {
        WorldTransform wt = scene_->worldTransform(*this, false);
        b.position = wt.position;
        Vec3 u0 = length(wt.col0) > 1e-6f ? unit(wt.col0) : Vec3{1.f, 0.f, 0.f};
        Vec3 c1 = wt.col1 - u0 * dot(wt.col1, u0);
        Vec3 u1 = length(c1) > 1e-6f ? unit(c1) : Vec3{0.f, 1.f, 0.f};
        Vec3 u2 = cross(u0, u1);
        b.orientation = glm::quat_cast(glm::mat3(u0, u1, u2));
    } else {
        b.position = tr.position;
        b.orientation = Quat{1.f, 0.f, 0.f, 0.f};
    }
    b.inverseMass = 0.0;
    if (const auto *col = tryGet<ColliderComponent>()) {
        b.shape = col->shape;
        b.radius = col->radius;
        b.segment = col->segment;
        b.half = col->half;
    }
    if (const auto *rb = tryGet<RigidBodyComponent>()) {
        b.velocity = rb->velocity;
        b.inverseMass = rb->inverseMass;
        b.friction = rb->friction;
        b.restitution = rb->restitution;
    }
    return b;
}

} // namespace sos
