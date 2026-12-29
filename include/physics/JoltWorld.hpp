#pragma once
#include "core/Math.hpp"
#include "physics/Ray.hpp"
#include "scene/ColliderComponent.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sos {

class DebugDraw;
class Scene;

/// Jolt Physics v5.2.0 simulation world owning PhysicsSystem, TempAllocator, JobSystem,
/// EnTT body sync, 1:1 TerrainAsset HeightFieldShape, CharacterVirtual, and spatial queries.
class JoltWorld {
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    JoltWorld();
    ~JoltWorld();
    JoltWorld(const JoltWorld &) = delete;
    JoltWorld &operator=(const JoltWorld &) = delete;

    void setGravity(Vec3 gravity);
    Vec3 gravity() const;

    /// Syncs EnTT entities to Jolt bodies, steps physics by fixedDt, and updates transforms/events.
    void step(double fixedDt, Scene &scene);

    /// Syncs EnTT entities into Jolt without stepping simulation (useful before raycasts in Edit mode).
    void syncBodies(Scene &scene);

    /// Clears all Jolt bodies and characters (used on Scene::clear()).
    void clear();

    void setLinearVelocity(std::uint64_t entityId, Vec3 velocity);
    void addForce(std::uint64_t entityId, Vec3 force);
    void addImpulse(std::uint64_t entityId, Vec3 impulse);
    void moveKinematic(std::uint64_t entityId, Vec3 targetPos, Quat targetRot, double dt);

    std::optional<RayHit> raycast(const Scene &scene, const Ray &ray, double maxDistance,
                                  std::uint32_t layerMask = PhysicsLayer::All,
                                  std::uint64_t ignoreEntity = 0) const;

    std::optional<SweepHit> sphereCast(const Scene &scene, const Ray &ray, double radius,
                                       double maxDistance,
                                       std::uint32_t layerMask = PhysicsLayer::All,
                                       std::uint64_t ignoreEntity = 0) const;

    std::optional<SweepHit> capsuleCast(const Scene &scene, const Ray &ray, double radius,
                                        double halfSegment, double maxDistance,
                                        std::uint32_t layerMask = PhysicsLayer::All,
                                        std::uint64_t ignoreEntity = 0) const;

    std::vector<std::uint64_t> overlapSphere(const Scene &scene, Vec3 center, double radius,
                                             std::uint32_t layerMask = PhysicsLayer::All,
                                             std::uint64_t ignoreEntity = 0) const;

    std::vector<std::uint64_t> overlapBox(const Scene &scene, Vec3 center, Vec3 halfExtents,
                                          std::uint32_t layerMask = PhysicsLayer::All,
                                          std::uint64_t ignoreEntity = 0) const;

    void drawDebug(DebugDraw &dbg, Vec3 cameraPos) const;
};

} // namespace sos
