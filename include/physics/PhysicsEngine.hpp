#pragma once
#include "core/ObjectPool.hpp"
#include "physics/CollisionWorld.hpp"
#include "physics/Ray.hpp"
#include <cstdint>
#include <vector>

namespace sos {
class Scene;
class Entity;
class PhysicsEngine {
    ObjectPool<RigidBody> slots{129};
    std::vector<Subscription> connections;

  public:
    CollisionWorld collision;
    explicit PhysicsEngine(WorldState &);
    auto bodies() { return slots.live(); }
    auto bodies() const { return slots.live(); }
    void reset(RigidBody player);
    bool spawn(RigidBody);
    void update(double dt);
    std::optional<RayHit> raycast(const Scene &, Ray, double maxDistance,
                                  const Entity *ignore = nullptr, bool triggers = true,
                                  std::uint32_t layerMask = 0xFFFFFFFFu) const;
    std::optional<SweepHit> sphereCast(const Scene &, Ray, double radius, double maxDistance,
                                       const Entity *ignore = nullptr, bool triggers = false,
                                       std::uint32_t layerMask = 0xFFFFFFFFu) const;
    std::optional<SweepHit> capsuleCast(const Scene &, Vec3 center, double radius,
                                        double halfSegment, Vec3 direction, double maxDistance,
                                        const Entity *ignore = nullptr, bool triggers = false,
                                        std::uint32_t layerMask = 0xFFFFFFFFu) const;
    std::vector<Entity> overlapSphere(const Scene &, Vec3 center, double radius,
                                      const Entity *ignore = nullptr, bool triggers = true,
                                      std::uint32_t layerMask = 0xFFFFFFFFu) const;
    std::vector<Entity> overlapBox(const Scene &, Vec3 center, Vec3 half,
                                   Quat orientation = Quat{1.f, 0.f, 0.f, 0.f},
                                   const Entity *ignore = nullptr, bool triggers = true,
                                   std::uint32_t layerMask = 0xFFFFFFFFu) const;
    void fixedUpdate(double dt);
};
} // namespace sos
