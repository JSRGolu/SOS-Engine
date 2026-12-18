#pragma once
#include <entt/entt.hpp>

namespace sos {
class Scene;
class Entity;

class Behavior {
    friend class Entity;
    friend class Scene;
    entt::entity ownerHandle_{entt::null};
    Scene *ownerScene_ = nullptr;
    bool started = false;

  protected:
    bool hasOwner() const { return ownerHandle_ != entt::null && ownerScene_ != nullptr; }
    Entity entity() const;
    Scene &scene() const { return *ownerScene_; }

  public:
    virtual ~Behavior() = default;
    virtual void onStart() {}
    virtual void onUpdate(double) {}
    virtual void onFixedUpdate(double) {}
    virtual void onCollisionEnter(Entity *) {}
    virtual void onCollisionStay(Entity *) {}
    virtual void onCollisionExit(Entity *) {}
    virtual void onTriggerEnter(Entity *) {}
    virtual void onTriggerStay(Entity *) {}
    virtual void onTriggerExit(Entity *) {}
};
} // namespace sos
