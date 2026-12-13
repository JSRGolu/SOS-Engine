#pragma once
namespace sos {
class Scene;
class Entity;
class Behavior {
    friend class Entity;
    friend class Scene;
    Entity *owner = nullptr;
    bool started = false;

  protected:
    bool hasOwner() const { return owner != nullptr; }
    Entity &entity() const { return *owner; }
    Scene &scene() const;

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
