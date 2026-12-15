#pragma once
#include "scene/AudioSourceComponent.hpp"
#include "scene/Behavior.hpp"
#include "scene/ColliderComponent.hpp"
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
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace sos {
/// Stable address until the end of its destruction frame. Persist IDs across frames.
class Entity {
    friend class Scene;
    Scene &parent;
    bool alive = true;
    std::vector<std::unique_ptr<Behavior>> scripts;
    std::uint64_t parentEntity = 0;
    std::vector<std::uint64_t> childEntities;
    // Dirty-flagged world transform cache (avoids recomputing static subtrees).
    mutable WorldTransform cachedWorld{};
    mutable Vec3 cachedPos{}, cachedRot{}, cachedScale{1, 1, 1};
    mutable std::optional<Quat> cachedOrient;
    mutable std::uint64_t cachedParentVersion = 0;
    mutable std::uint64_t worldVer = 0;
    mutable bool worldInitialized = false;

    Entity(Scene &s, std::uint64_t id, std::string name)
        : parent(s), id(id), name(std::move(name)) {}
    bool hasPendingScript() const {
        for (const auto &s : scripts)
            if (!s->started)
                return true;
        return false;
    }

  public:
    const std::uint64_t id;
    std::string name;
    TransformComponent transform; // Local transform relative to parent (world when parentId() == 0)
    std::optional<PointLightComponent> pointLight;
    std::optional<ReflectionProbeComponent> reflectionProbe;
    std::optional<MeshComponent> mesh;
    std::optional<InstancedMeshComponent> instancedMesh;
    std::optional<SkinnedMeshComponent> skinnedMesh;
    std::optional<TerrainComponent> terrain;
    std::optional<AudioSourceComponent> audioSource;
    std::optional<ParticleEmitterComponent> particles;
    std::optional<TrailComponent> trail;
    std::optional<RigidBodyComponent> body;
    std::optional<ColliderComponent> collider;
    std::optional<ScriptComponent> script;
    Scene &scene() const { return parent; }
    /// Marks this entity and all descendants for destruction at the end of the tick.
    void destroy();
    bool active() const { return alive; }
    /// Attaches this entity under `parentId` (0 detaches to root). Throws on self/cycle parenting.
    void setParent(std::uint64_t parentId);
    void clearParent() { setParent(0); }
    std::uint64_t parentId() const { return parentEntity; }
    std::span<const std::uint64_t> children() const { return childEntities; }
    std::uint64_t worldVersion() const { return worldVer; }

    /// Attaches a pre-constructed behavior instance (used by BehaviorRegistry).
    Behavior *attachBehavior(std::unique_ptr<Behavior> p) {
        if (!p)
            return nullptr;
        auto *raw = p.get();
        p->owner = this;
        scripts.push_back(std::move(p));
        return raw;
    }
    /// Attaches a behavior to this entity. Multiple behaviors may be attached to the same entity.
    template <class T, class... Args> T &attach(Args &&...args) {
        auto p = std::make_unique<T>(std::forward<Args>(args)...);
        auto &result = *p;
        p->owner = this;
        scripts.push_back(std::move(p));
        return result;
    }
    template <class T> T *getBehavior() {
        for (auto &s : scripts)
            if (auto *hit = dynamic_cast<T *>(s.get()))
                return hit;
        return nullptr;
    }
    template <class T> const T *getBehavior() const {
        for (const auto &s : scripts)
            if (const auto *hit = dynamic_cast<const T *>(s.get()))
                return hit;
        return nullptr;
    }
    std::size_t behaviorCount() const { return scripts.size(); }
    RigidBody shape() const;
};
} // namespace sos
