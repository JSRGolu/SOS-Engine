#pragma once
#include "ai/GameplayAi.hpp"
#include "core/Math.hpp"
#include "scene/Behavior.hpp"
#include "scene/BehaviorRegistry.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace vertical_slice {

/// Per-scene runtime HUD & gameplay telemetry shared across Vertical Slice behaviors.
struct VerticalSliceHudState {
    int beaconsActivated = 0;
    int totalBeacons = 3;
    int score = 0;
    int jumpPadLaunches = 0;
    int crateImpacts = 0;
    float lastCrateImpulse = 0.f;
    bool playerGrounded = true;
    std::string activeClip = "Idle";
    bool sentinelAlerted = false;
    bool showInteractHint = false;
    std::string interactHint = "Press [E] or Click to activate Beacon";
    std::uint64_t targetedBeaconId = 0;
    std::uint64_t heroId = 0;
};

class VerticalSliceStateStore {
  public:
    static VerticalSliceHudState &get(const sos::Scene *scene);
    static void reset(const sos::Scene *scene);
    static void erase(const sos::Scene *scene);
};

/// 3rd-person CharacterController + orbit CameraRig + Idle/Run glTF crossfading + raycast interaction.
class HeroControllerBehavior final : public sos::Behavior {
    float walkSpeed_ = 6.5f;
    float sprintSpeed_ = 9.5f;
    float jumpSpeed_ = 8.0f;
    float interactRange_ = 8.5f;
    float orbitSens_ = 0.008f;

    float yaw_ = 3.14159265f; // Initial facing -Z toward plateau/beacons
    bool hasPrevMouse_ = false;
    double prevMouseX_ = 0.0;
    double prevMouseY_ = 0.0;
    int currentClip_ = 0;

    sos::Vec3 forwardFromYaw() const;

  public:
    explicit HeroControllerBehavior(const sos::BehaviorRegistry::PropertyMap &props);
    void onStart() override;
    void onUpdate(double dt) override;
    void onFixedUpdate(double dt) override;

    int activeAnimClip() const { return currentClip_; }
};

/// Trigger pad launching CharacterController or Dynamic RigidBody upward with particles + spatial OGG.
class JumpPadBehavior final : public sos::Behavior {
    float launchSpeed_ = 16.0f;
    float cooldownSec_ = 0.35f;
    std::string audioClip_ = "audio/jump_pad.ogg";
    double cooldownTimer_ = 0.0;
    int launchCount_ = 0;

    void tryLaunch(sos::Entity *other);

  public:
    explicit JumpPadBehavior(const sos::BehaviorRegistry::PropertyMap &props);
    void onUpdate(double dt) override;
    void onTriggerEnter(sos::Entity *other) override;
    void onTriggerStay(sos::Entity *other) override;

    int launchCount() const { return launchCount_; }
};

/// Raycast-interactive energy beacon toggling PointLight + particle burst + spatial OGG chime.
class InteractBeaconBehavior final : public sos::Behavior {
    int beaconIndex_ = 1;
    float activeIntensity_ = 9.0f;
    float idleIntensity_ = 0.5f;
    std::string audioClip_ = "audio/beacon_chime.ogg";
    bool activated_ = false;
    bool awardedScore_ = false;

  public:
    explicit InteractBeaconBehavior(const sos::BehaviorRegistry::PropertyMap &props);
    void onStart() override;
    void toggle();
    bool isActivated() const { return activated_; }
};

/// AI Sentinel patrolling waypoints via NavMesh + detecting Hero via AiPerception::hasLineOfSight + FSM.
class SentinelAiBehavior final : public sos::Behavior {
  public:
    enum class State { Patrol = 0, Alert = 1 };

  private:
    std::vector<sos::Vec3> waypoints_;
    float sightRange_ = 14.0f;
    float patrolSpeed_ = 3.2f;
    float alertSpeed_ = 4.6f;

    sos::ai::WaypointPatrol patrol_;
    sos::ai::FiniteStateMachine<State> fsm_{State::Patrol};
    sos::Vec3 lastKnownPlayer_{};
    bool hasLastKnown_ = false;

  public:
    explicit SentinelAiBehavior(const sos::BehaviorRegistry::PropertyMap &props);
    void onStart() override;
    void onFixedUpdate(double dt) override;

    State state() const { return fsm_.currentState(); }
};

/// Dynamic supply crate impact listener recording Jolt ContactInfo impulses.
class CrateImpactBehavior final : public sos::Behavior {
    float impactThreshold_ = 1.5f;

  public:
    explicit CrateImpactBehavior(const sos::BehaviorRegistry::PropertyMap &props);
    using sos::Behavior::onCollisionEnter;
    void onCollisionEnter(sos::Entity *other, const sos::ContactInfo &info) override;
};

/// Ensures Behaviors.cpp translation unit is linked cleanly into binaries.
void registerVerticalSliceBehaviors();

} // namespace vertical_slice
