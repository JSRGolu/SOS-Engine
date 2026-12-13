#pragma once
#include "input/Command.hpp"
#include "player/PlayerState.hpp"
#include "physics/PhysicsEngine.hpp"
#include "render/Camera.hpp"
namespace sos {
class FirstPersonController {
    PhysicsEngine &physics;
    const WorldState &world;
    const PlayerState *state;
    Movement intent{};
    double bufferedJump = 0;

  public:
    Camera camera;
    FirstPersonController(PhysicsEngine &, const WorldState &);
    MotionMode mode() const {
        return state->mode();
    }
    bool flying() const {
        return mode() == MotionMode::Fly;
    }
    void transition(MotionMode target) {
        state = &PlayerState::get(target);
    }
    void move(Movement m) {
        intent = m;
    }
    void jump() {
        state->jump(*this);
    }
    void toggleFly() {
        state->toggleFly(*this);
    }
    void update(double dt) {
        state->update(*this, dt);
    }
    void fixedUpdate(double dt);
    void afterPhysics();
    void spawn();
    bool land();
    RigidBody &body() {
        return physics.bodies().front();
    }
    Vec3 desired(bool flight) const;
    void steer(double dt, double rate);
    void stepUp(double dt);
    void bufferJump() {
        bufferedJump = .12;
    }
    bool consumeJump();
};
} // namespace sos
