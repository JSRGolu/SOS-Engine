#pragma once
#include "ai/NavMesh.hpp"
#include "core/FixedClock.hpp"
#include "game/GameInput.hpp"
#include "game/HudCanvas.hpp"
#include "physics/JoltWorld.hpp"
#include "render/CameraRig.hpp"
#include "scene/Entity.hpp"
#include "scene/ProceduralWorld.hpp"
#include "scene/SceneAudio.hpp"
#include "scene/SceneLighting.hpp"
#include <entt/entt.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sos {
class UiContext;

/// Owns EnTT registry, parent-child hierarchy, contact history, fixed clock and optional streamed terrain.
class Scene {
    friend class Entity;
    using Pair = std::pair<std::uint64_t, std::uint64_t>;
    using Contacts = std::map<Pair, bool>; // pair -> wasTrigger

    entt::registry registry_;
    std::unordered_map<std::uint64_t, entt::entity> uuidMap_;
    Contacts previous;
    std::uint64_t next = 1;
    std::uint64_t sceneGeneration = 0;
    std::uint32_t dispatchDepth = 0;
    FixedClock clock;
    GameInput latchedFixedInput_;
    bool hasLatchedEdges_ = false;
    std::optional<std::string> requestedScene_;
    bool requestedQuit_ = false;

    struct DispatchScope {
        Scene &scene;
        explicit DispatchScope(Scene &s) : scene(s) { ++scene.dispatchDepth; }
        ~DispatchScope() {
            if (--scene.dispatchDepth == 0)
                scene.compactDead();
        }
    };

    void startScripts();
    void fixed(double);
    void simulate(double);
    void reparent(Entity, std::uint64_t newParentId);
    void destroySubtree(Entity);
    void compactDead();

  protected:
    virtual void onUpdate(double) {}

  public:
    Scene();
    virtual ~Scene();
    virtual void build() = 0;
    virtual void drawHud(HudCanvas &) const {}
    /// Optional interactive immediate-mode UI hook (buttons, sliders, toggles, panels).
    virtual void drawUi(UiContext &) {}

    WorldState terrain;
    std::unique_ptr<JoltWorld> physics;
    std::shared_ptr<NavMesh> navMesh;
    std::unique_ptr<ProceduralWorld> procedural;
    SceneLighting lighting;
    SceneAudio audio;
    CameraRig rig;
    std::uint64_t cameraTarget = 0;
    bool interpolateTransforms = true;
    GameInput input;

    entt::registry &registry() { return registry_; }
    const entt::registry &registry() const { return registry_; }

    double interpolationAlpha() const { return clock.alpha(); }
    Entity spawn(std::string name, Vec3 position = {});
    /// Spawns an entity with an explicit non-zero ID (for ID-preserving snapshots & Undo).
    Entity spawnWithId(std::uint64_t id, std::string name, Vec3 position = {});
    std::uint64_t nextEntityId() const { return next; }
    void setNextEntityId(std::uint64_t nextId);
    /// Immediately compacts entities marked destroyed (safe outside tick(), e.g. Edit Mode).
    void flushDestroyed();
    /// O(1) lookup by entity ID. Returns invalid Entity if destroyed or unknown.
    Entity find(std::uint64_t) const;
    /// Finds the first entity with matching name (skipping inactive entities unless includeInactive is true).
    Entity findByName(std::string_view name, bool includeInactive = false) const;
    /// Resolves and caches the entity's world transform across any parent-child hierarchy.
    WorldTransform worldTransform(const Entity &, bool interpolated = false) const;
    /// Updates dirty worldMatrix caches across the entity hierarchy.
    void updateWorldTransforms();
    std::vector<Entity> entities() const;
    /// Removes all entities and resets contact history (used by SceneSerializer).
    void clear();
    void enableWorld(Seeds seeds = {}, int radius = 3, int budget = 2);
    void tick(double dt, const GameInput &);
    /// Steps particle emitters & ribbon trails without running physics/scripts (Edit-Mode VFX preview).
    void stepEffects(double dt);
    /// Marks all ReflectionProbeComponents in the scene dirty so cubemaps rebake on next render.
    void invalidateReflectionProbes();
    /// Requests the host (GameHost / SosRuntime) to switch to a registered scene by name.
    void requestScene(std::string sceneName) { requestedScene_ = std::move(sceneName); }
    /// Requests the host (GameHost / SosRuntime) to exit cleanly.
    void requestQuit() { requestedQuit_ = true; }
    std::optional<std::string> takeRequestedScene() {
        auto out = std::move(requestedScene_);
        requestedScene_.reset();
        return out;
    }
    bool takeRequestedQuit() {
        bool q = requestedQuit_;
        requestedQuit_ = false;
        return q;
    }
};

// --- Inline EnTT Entity & Behavior methods ---

inline Entity Behavior::entity() const { return Entity{ownerHandle_, ownerScene_}; }

inline bool Entity::valid() const {
    return scene_ != nullptr && handle_ != entt::null && scene_->registry().valid(handle_) &&
           !scene_->registry().all_of<PendingDestroyComponent>(handle_);
}

inline std::uint64_t Entity::uuid() const {
    return valid() ? scene_->registry().get<IdComponent>(handle_).id : 0;
}

inline std::string &Entity::name() { return scene_->registry().get<TagComponent>(handle_).name; }

inline const std::string &Entity::name() const {
    return scene_->registry().get<TagComponent>(handle_).name;
}

inline bool Entity::active() const {
    return valid() && scene_->registry().get<TagComponent>(handle_).active;
}

inline TransformComponent &Entity::transform() {
    auto &tr = scene_->registry().get<TransformComponent>(handle_);
    tr.dirty = true;
    return tr;
}

inline const TransformComponent &Entity::transform() const {
    return scene_->registry().get<TransformComponent>(handle_);
}

template <class T, class... Args> T &Entity::emplace(Args &&...args) {
    return scene_->registry().emplace_or_replace<T>(handle_, std::forward<Args>(args)...);
}

template <class T> T &Entity::get() { return scene_->registry().get<T>(handle_); }

template <class T> const T &Entity::get() const { return scene_->registry().get<T>(handle_); }

template <class T> T *Entity::tryGet() {
    return valid() ? scene_->registry().try_get<T>(handle_) : nullptr;
}

template <class T> const T *Entity::tryGet() const {
    return valid() ? scene_->registry().try_get<T>(handle_) : nullptr;
}

template <class T> bool Entity::has() const {
    return valid() && scene_->registry().any_of<T>(handle_);
}

template <class T> void Entity::remove() {
    if (valid())
        scene_->registry().remove<T>(handle_);
}

inline std::uint64_t Entity::parentId() const {
    if (const auto *rel = tryGet<RelationshipComponent>())
        return rel->parent;
    return 0;
}

inline std::span<const std::uint64_t> Entity::children() const {
    if (const auto *rel = tryGet<RelationshipComponent>())
        return rel->children;
    return {};
}

inline std::uint64_t Entity::worldVersion() const {
    if (const auto *tr = tryGet<TransformComponent>())
        return tr->worldVersion;
    return 0;
}

template <class T> T *Entity::getBehavior() {
    if (auto *bc = tryGet<BehaviorComponent>()) {
        for (auto &s : bc->instances)
            if (auto *hit = dynamic_cast<T *>(s.get()))
                return hit;
    }
    return nullptr;
}

template <class T> const T *Entity::getBehavior() const {
    if (const auto *bc = tryGet<BehaviorComponent>()) {
        for (const auto &s : bc->instances)
            if (const auto *hit = dynamic_cast<const T *>(s.get()))
                return hit;
    }
    return nullptr;
}

inline std::size_t Entity::behaviorCount() const {
    if (const auto *bc = tryGet<BehaviorComponent>())
        return bc->instances.size();
    return 0;
}

inline bool Entity::hasPendingScript() const {
    if (const auto *bc = tryGet<BehaviorComponent>()) {
        for (const auto &s : bc->instances)
            if (!s->started)
                return true;
    }
    return false;
}

} // namespace sos
