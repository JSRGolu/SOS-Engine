#include "player/FirstPersonController.hpp"
namespace sos {
namespace {
class GroundedState final : public PlayerState {
  public:
    MotionMode mode() const override {
        return MotionMode::Grounded;
    }
    void fixedUpdate(FirstPersonController &p, double dt) const override {
        p.steer(dt, 24);
        if (p.consumeJump()) {
            p.body().velocity.y = 5.6;
            p.transition(MotionMode::Airborne);
        } else {
            p.stepUp(dt);
        }
    }
};
class AirborneState final : public PlayerState {
  public:
    MotionMode mode() const override {
        return MotionMode::Airborne;
    }
    void fixedUpdate(FirstPersonController &p, double dt) const override {
        p.steer(dt, 5);
    }
};
class FlyState final : public PlayerState {
  public:
    MotionMode mode() const override {
        return MotionMode::Fly;
    }
    void update(FirstPersonController &p, double dt) const override {
        p.camera.position += p.desired(true) * float(dt);
    }
    void fixedUpdate(FirstPersonController &, double) const override {}
    void afterPhysics(FirstPersonController &) const override {}
    void jump(FirstPersonController &) const override {}
    void toggleFly(FirstPersonController &p) const override {
        if (p.land()) {
            p.transition(MotionMode::Airborne);
        }
    }
};
} // namespace
const PlayerState &PlayerState::get(MotionMode mode) {
    static const GroundedState ground;
    static const AirborneState air;
    static const FlyState fly;
    switch (mode) {
    case MotionMode::Grounded:
        return ground;
    case MotionMode::Fly:
        return fly;
    default:
        return air;
    }
}
void PlayerState::jump(FirstPersonController &p) const {
    p.bufferJump();
}
void PlayerState::afterPhysics(FirstPersonController &p) const {
    p.transition(p.body().grounded ? MotionMode::Grounded : MotionMode::Airborne);
    p.camera.position = p.body().position + Vec3{0, .67, 0};
}
void PlayerState::toggleFly(FirstPersonController &p) const {
    p.consumeJump();
    p.transition(MotionMode::Fly);
}
} // namespace sos
