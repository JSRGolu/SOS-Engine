#include "game/CharacterMotor.hpp"
namespace sos {
void CharacterMotor::step(Entity &e, Movement input, double yaw, double dt) {
    auto *bp = e.tryGet<RigidBodyComponent>();
    if (!bp)
        return;
    auto &b = *bp;
    Vec3 f{std::sin(yaw), 0.f, -std::cos(yaw)}, r{std::cos(yaw), 0.f, std::sin(yaw)};
    auto direction = f * float(input.forward) + r * float(input.right);
    auto goal = direction * float((input.sprint ? 8.0 : 4.5) / std::max(1.0, double(length(direction))));
    double gain = 1.0 - std::exp(-dt * (b.grounded ? 28.0 : 7.0));
    b.velocity.x += float((goal.x - b.velocity.x) * gain);
    b.velocity.z += float((goal.z - b.velocity.z) * gain);
    if (jumpBuffer > 0 && b.grounded) {
        b.velocity.y = 5.6;
        jumpBuffer = 0;
    }
    jumpBuffer = std::max(0., jumpBuffer - dt);
}
} // namespace sos
