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

} // namespace sos
