#pragma once
#include "core/Math.hpp"
#include <entt/entt.hpp>

namespace sos {
class Scene;
class Entity;

struct ContactInfo {
    Vec3 point{0.f, 0.f, 0.f};
    Vec3 normal{0.f, 1.f, 0.f};
    float impulse = 0.f;
};

class Behavior {
    friend class Entity;
    friend class Scene;
    entt::entity ownerHandle_{entt::null};
    Scene *ownerScene_ = nullptr;
    bool started = false;
    bool wasActive_ = true;

  protected:
    bool hasOwner() const { return ownerHandle_ != entt::null && ownerScene_ != nullptr; }
    Entity entity() const;
    Scene &scene() const { return *ownerScene_; }

  public:
    virtual ~Behavior() = default;
    virtual void onStart() {}
    virtual void onUpdate(double) {}
    virtual void onLateUpdate(double) {}
    virtual void onFixedUpdate(double) {}
    virtual void onDestroy() {}
    virtual void onEnable() {}
    virtual void onDisable() {}
    virtual void onCollisionEnter(Entity *) {}
    virtual void onCollisionStay(Entity *) {}
    virtual void onCollisionEnter(Entity *other, const ContactInfo &) { onCollisionEnter(other); }
    virtual void onCollisionStay(Entity *other, const ContactInfo &) { onCollisionStay(other); }
    virtual void onCollisionExit(Entity *) {}
    virtual void onTriggerEnter(Entity *) {}
    virtual void onTriggerStay(Entity *) {}
    virtual void onTriggerExit(Entity *) {}
};
} // namespace sos
