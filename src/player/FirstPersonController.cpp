#include "player/FirstPersonController.hpp"
namespace sos {
FirstPersonController::FirstPersonController(PhysicsEngine &p, const WorldState &w)
    : physics(p), world(w), state(&PlayerState::get(MotionMode::Airborne)) {}
void FirstPersonController::spawn() {
    auto c = world.find({0, 0});
    if (!c) {
        throw std::logic_error("Spawn tile must be resident");
    }
    auto b = RigidBody::player({0, c->height(0, 0) + 1.1, 0});
    while (physics.collision.deepest(b)) {
        b.position.y += .25;
    }
    physics.reset(b);
    intent = {};
    bufferedJump = 0;
    transition(MotionMode::Airborne);
    afterPhysics();
}
bool FirstPersonController::land() {
    auto point = camera.position - Vec3{0, .67, 0};
    auto c = world.find(locate(point.x, point.z));
    if (!c) {
        return false;
    }
    auto &b = body();
    b.position = point;
    b.velocity = {};
    b.grounded = false;
    if (physics.collision.deepest(b)) {
        auto local = point - origin(c->coord);
        b.position.y = c->height(local.x, local.z) + 1.2;
        while (physics.collision.deepest(b)) {
            b.position.y += .3;
        }
    }
    camera.position = b.position + Vec3{0, .67, 0};
    return true;
}
Vec3 FirstPersonController::desired(bool flight) const {
    Vec3 forward = camera.forward();
    if (!flight) {
        forward = unit({forward.x, 0, forward.z});
    }
    Vec3 v = forward * float(intent.forward) + camera.right() * float(intent.right);
    if (flight) {
        v.y += float(intent.vertical);
    }
    return v * float((flight ? 14.0 : 4.3) * (intent.sprint ? 1.85 : 1.0) /
                     std::max(1.0, double(length(v))));
}
void FirstPersonController::steer(double dt, double rate) {
    auto &b = body();
    auto v = desired(false);
    double gain = 1 - std::exp(-dt * rate);
    b.velocity.x += (v.x - b.velocity.x) * gain;
    b.velocity.z += (v.z - b.velocity.z) * gain;
}
void FirstPersonController::stepUp(double dt) {
    if (length(desired(false)) < .1) {
        return;
    }
    auto &b = body();
    auto ahead = b;
    ahead.position += Vec3{b.velocity.x * dt, 0, b.velocity.z * dt};
    auto hit = physics.collision.deepest(ahead);
    if (!hit || std::abs(hit->normal.y) >= .55) {
        return;
    }
    for (int i = 1; i <= 7; ++i) {
        ahead.position.y = b.position.y + i * .05;
        if (physics.collision.deepest(ahead)) {
            continue;
        }
        ahead.position.y -= .055;
        auto support = physics.collision.deepest(ahead);
        if (support && support->normal.y > .62) {
            b.position.y += i * .05;
        }
        break;
    }
}
bool FirstPersonController::consumeJump() {
    bool result = bufferedJump > 0;
    bufferedJump = 0;
    return result;
}
void FirstPersonController::fixedUpdate(double dt) {
    state->fixedUpdate(*this, dt);
    bufferedJump = std::max(0., bufferedJump - dt);
}
void FirstPersonController::afterPhysics() {
    state->afterPhysics(*this);
}
} // namespace sos
