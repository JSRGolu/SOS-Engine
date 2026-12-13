#pragma once
#include "input/Command.hpp"
#include "scene/Entity.hpp"
namespace sos {
/// Accelerates an upright character in the horizontal view basis; jump is buffered to a physics
/// tick.
class CharacterMotor {
    double jumpBuffer = 0;

  public:
    void requestJump() { jumpBuffer = .12; }
    void step(Entity &, Movement, double yaw, double dt);
};
} // namespace sos
