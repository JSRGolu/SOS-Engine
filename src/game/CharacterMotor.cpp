#include "game/CharacterMotor.hpp"
namespace sos {
void CharacterMotor::step(Entity &e, Movement input, double yaw, double dt) {
    auto &b = e.body.value();
    Vec3 f{std::sin(yaw), 0, -std::cos(yaw)}, r{std::cos(yaw), 0, std::sin(yaw)};
    auto direction = f * input.forward + r * input.right;
    auto goal = direction * ((input.sprint ? 8. : 4.5) / std::max(1., length(direction)));
    double gain = 1 - std::exp(-dt * (b.grounded ? 28 : 7));
    b.velocity.x += (goal.x - b.velocity.x) * gain;
    b.velocity.z += (goal.z - b.velocity.z) * gain;
    if (jumpBuffer > 0 && b.grounded) {
        b.velocity.y = 5.6;
        jumpBuffer = 0;
    }
    jumpBuffer = std::max(0., jumpBuffer - dt);
}
} // namespace sos
