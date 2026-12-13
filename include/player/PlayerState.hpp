#pragma once
namespace sos {
class FirstPersonController;
enum class MotionMode { Grounded, Airborne, Fly };
/// States are immutable; per-player input and jump buffering belong to the controller component.
class PlayerState {
  public:
    virtual ~PlayerState() = default;
    virtual MotionMode mode() const = 0;
    virtual void update(FirstPersonController &, double) const {}
    virtual void fixedUpdate(FirstPersonController &, double) const = 0;
    virtual void afterPhysics(FirstPersonController &) const;
    virtual void jump(FirstPersonController &) const;
    virtual void toggleFly(FirstPersonController &) const;
    static const PlayerState &get(MotionMode);
};
} // namespace sos
