#pragma once
#include "core/WorldState.hpp"
#include "physics/RigidBody.hpp"
#include <optional>
namespace sos {
/// Queries resident chunks directly, so publication and eviction also update collision data.
class CollisionWorld {
    const WorldState &world;
    std::unordered_map<Coord, std::vector<Box>, CoordHash> statics;
    std::vector<Subscription> connections;
    void rebuild(const ChunkData &);

  public:
    explicit CollisionWorld(WorldState &w);
    bool resident(Vec3 position) const;
    std::optional<double> field(Vec3) const;
    std::optional<Contact> deepest(const RigidBody &) const;
    static std::optional<Contact> pair(const RigidBody &, const RigidBody &);
};
} // namespace sos
