#pragma once
#include "core/WorldState.hpp"
#include "physics/RigidBody.hpp"
#include <span>
namespace sos {
/// Insert each AABB into every overlapped horizontal chunk. Emit a pair only in its first shared
/// cell.
class BodyPartition {
  public:
    using Pair = std::pair<std::size_t, std::size_t>;
    static std::vector<Pair> candidates(std::span<const RigidBody>);
};
} // namespace sos
