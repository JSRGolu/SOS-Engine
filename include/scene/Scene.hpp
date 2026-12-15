#pragma once
#include "core/FixedClock.hpp"
#include "game/GameInput.hpp"
#include "game/HudCanvas.hpp"
#include "physics/PhysicsEngine.hpp"
#include "render/CameraRig.hpp"
#include "scene/Entity.hpp"
#include "scene/ProceduralWorld.hpp"
#include "scene/SceneAudio.hpp"
#include "scene/SceneLighting.hpp"
#include <map>
#include <unordered_map>
namespace sos {
class UiContext;
/// Owns entities, parent-child hierarchy, contact history, fixed clock and optional streamed terrain.
class Scene {
    friend class Entity;
    using Pair = std::pair<std::uint64_t, std::uint64_t>;
    using Contacts = std::map<Pair, bool>; // pair -> wasTrigger
    std::vector<std::unique_ptr<Entity>> objects;
    std::vector<std::unique_ptr<Entity>> deferredRelease;
    std::unordered_map<std::uint64_t, std::size_t> idIndex;
    Contacts previous;
    std::uint64_t next = 1;
    std::uint64_t sceneGeneration = 0;
    std::uint32_t dispatchDepth = 0;
    FixedClock clock;
    std::optional<std::string> requestedScene_;
    bool requestedQuit_ = false;
    struct DispatchScope {
        Scene &scene;
        explicit DispatchScope(Scene &s) : scene(s) { ++scene.dispatchDepth; }
        ~DispatchScope() {
            if (--scene.dispatchDepth == 0)
                scene.deferredRelease.clear();
        }
    };
    void startScripts();
    void fixed(double);
    void simulate(double);
    void reparent(Entity &, std::uint64_t newParentId);
    void destroySubtree(Entity &);
    void compactDead();

  protected:
    virtual void onUpdate(double) {}

  public:
    virtual ~Scene();
    virtual void build() = 0;
    virtual void drawHud(HudCanvas &) const {}
    /// Optional interactive immediate-mode UI hook (buttons, sliders, toggles, panels).
    virtual void drawUi(UiContext &) {}
    WorldState terrain;
    PhysicsEngine physics{terrain};
    std::unique_ptr<ProceduralWorld> procedural;
    SceneLighting lighting;
    SceneAudio audio;
    CameraRig rig;
    std::uint64_t cameraTarget = 0;
    bool interpolateTransforms = true;
    GameInput input;
    double interpolationAlpha() const { return clock.alpha(); }
    Entity &spawn(std::string name, Vec3 position = {});
    /// Spawns an entity with an explicit non-zero ID (for ID-preserving snapshots & Undo).
    Entity &spawnWithId(std::uint64_t id, std::string name, Vec3 position = {});
    std::uint64_t nextEntityId() const { return next; }
    void setNextEntityId(std::uint64_t nextId);
    /// Immediately compacts entities marked destroyed (safe outside tick(), e.g. Edit Mode).
    void flushDestroyed();
    /// O(1) lookup by entity ID. Returns nullptr if destroyed or unknown.
    Entity *find(std::uint64_t) const;
    /// Finds the first active entity with matching name, or nullptr.
    Entity *findByName(std::string_view name) const;
    /// Resolves and caches the entity's world transform across any parent-child hierarchy.
    /// Static subtrees are never recomputed. When `interpolated` is true, physics bodies
    /// blend smoothly between 60 Hz ticks and propagate down to children.
    WorldTransform worldTransform(const Entity &, bool interpolated = false) const;
    const auto &entities() const { return objects; }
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
} // namespace sos
