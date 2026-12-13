#pragma once
#include "physics/RigidBody.hpp"
namespace sos {
/// Resolves one penetration with mass-weighted correction and frictional impulses.
class Solver {
  public:
    static void resolve(RigidBody &, RigidBody *other, Contact);
};
} // namespace sos
