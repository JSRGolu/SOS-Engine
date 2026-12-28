#pragma once
#include "scene/AudioSourceComponent.hpp"
#include "scene/Behavior.hpp"
#include "scene/ColliderComponent.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/PointLightComponent.hpp"
#include "scene/ReflectionProbeComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/ScriptBehavior.hpp"
#include "scene/SkinnedMeshComponent.hpp"
#include "scene/TerrainAsset.hpp"
#include "scene/TrailComponent.hpp"
#include "scene/TransformComponent.hpp"
#include <entt/entt.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace sos {

class Scene;
struct RigidBody;

/// Lightweight handle to an EnTT entity inside a Scene.
class Entity {
    friend class Scene;
    friend class Behavior;
    entt::entity handle_{entt::null};
    Scene *scene_ = nullptr;

    bool hasPendingScript() const;

  public:
    Entity() = default;
    Entity(entt::entity handle, Scene *scene) : handle_(handle), scene_(scene) {}

    bool valid() const;
    bool alive() const { return valid(); }
    explicit operator bool() const { return valid(); }
    bool operator==(const Entity &o) const { return handle_ == o.handle_ && scene_ == o.scene_; }
    bool operator!=(const Entity &o) const { return !(*this == o); }

    entt::entity handle() const { return handle_; }
    Scene &scene() const { return *scene_; }

    std::uint64_t uuid() const;
    std::uint64_t id() const { return uuid(); }
    std::string &name();
    const std::string &name() const;
    bool active() const;

    TransformComponent &transform();
    const TransformComponent &transform() const;

    template <class T, class... Args> T &emplace(Args &&...args);
    template <class T> T &get();
    template <class T> const T &get() const;
    template <class T> T *tryGet();
    template <class T> const T *tryGet() const;
    template <class T> bool has() const;
    template <class T> void remove();

    /// Marks this entity and all descendants for destruction at the end of the tick.
    void destroy();
    /// Attaches this entity under `parentId` (0 detaches to root). Throws on self/cycle parenting.
    void setParent(std::uint64_t parentId);
    void clearParent() { setParent(0); }
    std::uint64_t parentId() const;
    std::span<const std::uint64_t> children() const;
    std::uint64_t worldVersion() const;

    /// Attaches a pre-constructed behavior instance (used by BehaviorRegistry).
    Behavior *attachBehavior(std::unique_ptr<Behavior> p);

    /// Attaches a behavior to this entity. Multiple behaviors may be attached to the same entity.
    template <class T, class... Args> T &attach(Args &&...args) {
        auto p = std::make_unique<T>(std::forward<Args>(args)...);
        auto &result = *p;
        attachBehavior(std::move(p));
        return result;
    }

    template <class T> T *getBehavior();
    template <class T> const T *getBehavior() const;
    std::size_t behaviorCount() const;
};

} // namespace sos
