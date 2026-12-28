#include "Behaviors.hpp"
#include "ai/NavAgentComponent.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Components.hpp"
#include "scene/Entity.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/PointLightComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace vertical_slice {
namespace {

std::mutex gStateMtx;
std::unordered_map<const sos::Scene *, VerticalSliceHudState> gSceneStates;

float wrapAngle(float rad) {
    constexpr float kTwoPi = float(2.0 * sos::pi);
    return std::remainder(rad, kTwoPi);
}

} // namespace

VerticalSliceHudState &VerticalSliceStateStore::get(const sos::Scene *scene) {
    std::lock_guard<std::mutex> lock(gStateMtx);
    return gSceneStates[scene];
}

void VerticalSliceStateStore::reset(const sos::Scene *scene) {
    std::lock_guard<std::mutex> lock(gStateMtx);
    gSceneStates[scene] = VerticalSliceHudState{};
}

void VerticalSliceStateStore::erase(const sos::Scene *scene) {
    std::lock_guard<std::mutex> lock(gStateMtx);
    gSceneStates.erase(scene);
}

// ---------------------------------------------------------------------------
// HeroControllerBehavior
// ---------------------------------------------------------------------------

HeroControllerBehavior::HeroControllerBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
    sos::PropertyBag bag{&props};
    walkSpeed_ = bag.getFloat("walkSpeed", 6.5f);
    sprintSpeed_ = bag.getFloat("sprintSpeed", 9.5f);
    jumpSpeed_ = bag.getFloat("jumpSpeed", 8.0f);
    interactRange_ = bag.getFloat("interactRange", 8.5f);
    orbitSens_ = bag.getFloat("orbitSens", 0.008f);
}

sos::Vec3 HeroControllerBehavior::forwardFromYaw() const {
    // hero_rigged.glb faces +Z at yaw=0.
    return sos::unit({std::sin(yaw_), 0.f, std::cos(yaw_)}, {0.f, 0.f, -1.f});
}

void HeroControllerBehavior::onStart() {
    auto e = entity();
    auto &st = VerticalSliceStateStore::get(&scene());
    st.heroId = e.uuid();
    st.activeClip = "Idle";

    // Sync initial yaw from entity transform
    const sos::Vec3 fwd = sos::rotateVec(e.transform().localRotationQuat(), {0.f, 0.f, 1.f});
    yaw_ = std::atan2(fwd.x, fwd.z);

    // Configure 3rd-person orbit CameraRig targeting the Hero
    auto &rig = scene().rig;
    rig.mode = sos::CameraMode::ThirdPerson;
    rig.orbitEnabled = true;
    rig.avoidCollisions = true;
    rig.orbitTargetOffset = {0.f, 1.35f, 0.f};
    rig.orbitDistance = std::clamp(rig.orbitDistance, 3.0, 18.0);
    scene().cameraTarget = e.uuid();

    if (auto *gm = e.tryGet<sos::GltfModelComponent>()) {
        gm->activeClip = 0;
        gm->playing = true;
        gm->loop = true;
        currentClip_ = 0;
    }
}

void HeroControllerBehavior::onUpdate(double dt) {
    auto e = entity();
    const auto &in = scene().input;
    auto &rig = scene().rig;
    rig.mode = sos::CameraMode::ThirdPerson;
    rig.orbitEnabled = true;
    scene().cameraTarget = e.uuid();

    // 1. Third-person camera orbit from lookX/Y, RMB drag, scroll wheel, or Q/Z keys
    double dYaw = 0.0;
    double dPitch = 0.0;
    double dZoom = 0.0;

    if (std::abs(in.lookX) > 1e-6 || std::abs(in.lookY) > 1e-6) {
        dYaw -= in.lookX * double(orbitSens_);
        dPitch += in.lookY * double(orbitSens_);
    }

    if (in.mouseRight.down) {
        if (hasPrevMouse_) {
            dYaw -= (in.mouseX - prevMouseX_) * double(orbitSens_);
            dPitch += (in.mouseY - prevMouseY_) * double(orbitSens_);
        }
        prevMouseX_ = in.mouseX;
        prevMouseY_ = in.mouseY;
        hasPrevMouse_ = true;
    } else {
        hasPrevMouse_ = false;
    }

    if (in.keyDown(sos::KeyCode::Q))
        dYaw += 1.8 * dt;
    if (in.keyDown(sos::KeyCode::C))
        dYaw -= 1.8 * dt;

    if (std::abs(in.scrollY) > 1e-6)
        dZoom -= in.scrollY * 0.65;

    if (dYaw != 0.0 || dPitch != 0.0 || dZoom != 0.0)
        rig.orbit(dYaw, dPitch, dZoom);

    // 2. Animation crossfading between "Idle" (0) and "Run" (1) based on horizontal speed
    float horizSpeed = 0.f;
    bool grounded = true;
    if (const auto *cc = e.tryGet<sos::CharacterControllerComponent>()) {
        horizSpeed = std::hypot(cc->velocity.x, cc->velocity.z);
        grounded = cc->grounded;
    }

    const int desiredClip = (horizSpeed > 0.35f) ? 1 : 0;
    if (auto *gm = e.tryGet<sos::GltfModelComponent>()) {
        if (desiredClip != currentClip_) {
            gm->blendToClip(desiredClip, 0.2f);
            currentClip_ = desiredClip;
        }
    }

    auto &st = VerticalSliceStateStore::get(&scene());
    st.playerGrounded = grounded;
    st.activeClip = (currentClip_ == 1) ? "Run" : "Idle";
}

void HeroControllerBehavior::onFixedUpdate(double dt) {
    auto e = entity();
    const auto &in = scene().input;

    // 1. Camera-relative horizontal movement
    const float mx = float(in.movement.right + in.gamepadMoveX);
    const float mz = float(in.movement.forward + in.gamepadMoveY);

    sos::Vec3 camFwd = scene().rig.camera.forward();
    camFwd.y = 0.f;
    camFwd = sos::unit(camFwd, {0.f, 0.f, -1.f});
    sos::Vec3 camRight = sos::unit(sos::cross(camFwd, {0.f, 1.f, 0.f}), {1.f, 0.f, 0.f});

    sos::Vec3 wish = camRight * mx + camFwd * mz;
    const float wishLen = sos::length(wish);
    if (wishLen > 1.f)
        wish = wish * (1.f / wishLen);

    const float speed = in.movement.sprint ? sprintSpeed_ : walkSpeed_;
    if (auto *cc = e.tryGet<sos::CharacterControllerComponent>()) {
        cc->wishVelocity = wish * speed;
        cc->jumpSpeed = jumpSpeed_;
        if (in.jump)
            cc->jumpRequested = true;
    } else {
        e.transform().position += wish * float(speed * dt);
    }

    // Smoothly turn hero toward movement direction (+Z local front)
    if (wishLen > 0.05f) {
        const float targetYaw = std::atan2(wish.x, wish.z);
        const float diff = wrapAngle(targetYaw - yaw_);
        const float turnAlpha = std::clamp(float(dt) * 12.f, 0.f, 1.f);
        yaw_ = wrapAngle(yaw_ + diff * turnAlpha);
        auto &tr = e.transform();
        tr.rotation = {0.f, yaw_, 0.f};
        tr.orientation = sos::quatFromAxisAngle({0.f, 1.f, 0.f}, yaw_);
    }

    // 2. Raycast-based beacon detection & interaction (E / Interact or Fire)
    const sos::Vec3 heroPos = scene().worldTransform(e, false).position;
    const sos::Vec3 eyePos = heroPos + sos::Vec3{0.f, 1.25f, 0.f};
    const sos::Vec3 heroFwd = forwardFromYaw();

    auto findBeaconAlongRay = [&](const sos::Ray &r, double maxDist) -> InteractBeaconBehavior * {
        if (!scene().physics)
            return nullptr;
        auto hit = scene().physics->raycast(scene(), r, maxDist, sos::PhysicsLayer::All, e.uuid());
        if (!hit || hit->entity == 0)
            return nullptr;
        sos::Entity hitEnt = scene().find(hit->entity);
        return hitEnt ? hitEnt.getBehavior<InteractBeaconBehavior>() : nullptr;
    };

    // Prefer hero forward ray; if nothing hit, also test camera look ray from eyePos
    InteractBeaconBehavior *targetBeacon =
        findBeaconAlongRay(sos::Ray{eyePos, heroFwd}, double(interactRange_));
    if (!targetBeacon) {
        sos::Vec3 camLook = sos::unit(scene().rig.camera.forward(), heroFwd);
        targetBeacon =
            findBeaconAlongRay(sos::Ray{eyePos, camLook}, double(interactRange_) + 3.0);
    }

    auto &st = VerticalSliceStateStore::get(&scene());
    if (targetBeacon) {
        st.showInteractHint = true;
        st.interactHint = targetBeacon->isActivated()
                              ? "Press [E] / Click: Deactivate Beacon"
                              : "Press [E] / Click: Activate Beacon";
        if (in.interact || in.fire) {
            targetBeacon->toggle();
        }
    } else {
        st.showInteractHint = false;
    }
}

// ---------------------------------------------------------------------------
// JumpPadBehavior
// ---------------------------------------------------------------------------

JumpPadBehavior::JumpPadBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
    sos::PropertyBag bag{&props};
    launchSpeed_ = bag.getFloat("launchSpeed", 16.0f);
    cooldownSec_ = bag.getFloat("cooldown", 0.35f);
    audioClip_ = bag.getString("audioClip", "audio/jump_pad.ogg");
}

void JumpPadBehavior::onUpdate(double dt) {
    if (cooldownTimer_ > 0.0)
        cooldownTimer_ = std::max(0.0, cooldownTimer_ - dt);
}

void JumpPadBehavior::tryLaunch(sos::Entity *other) {
    if (!other || !other->valid() || cooldownTimer_ > 0.0)
        return;

    bool launched = false;
    if (auto *cc = other->tryGet<sos::CharacterControllerComponent>()) {
        if (cc->velocity.y < launchSpeed_ * 0.5f) {
            cc->velocity.y = launchSpeed_;
            cc->grounded = false;
            cc->jumpRequested = false;
            if (scene().physics) {
                scene().physics->setLinearVelocity(other->uuid(),
                                                   {cc->velocity.x, launchSpeed_, cc->velocity.z});
            }
            launched = true;
        }
    } else if (auto *rb = other->tryGet<sos::RigidBodyComponent>();
               rb && rb->motion == sos::MotionType::Dynamic) {
        if (rb->velocity.y < launchSpeed_ * 0.5f) {
            rb->velocity.y = launchSpeed_;
            if (scene().physics) {
                scene().physics->setLinearVelocity(other->uuid(),
                                                   {rb->velocity.x, launchSpeed_, rb->velocity.z});
            }
            launched = true;
        }
    }

    if (!launched)
        return;

    cooldownTimer_ = double(cooldownSec_);
    ++launchCount_;

    auto self = entity();
    if (auto *pt = self.tryGet<sos::ParticleEmitterComponent>())
        pt->emitBurst(36);

    const sos::Vec3 worldPos = scene().worldTransform(self, false).position;
    if (!audioClip_.empty())
        scene().audio.playAt(audioClip_, worldPos, 0.9f, 1.0f, 3.0f, 40.0f, sos::AudioBus::Sfx);

    auto &st = VerticalSliceStateStore::get(&scene());
    ++st.jumpPadLaunches;
}

void JumpPadBehavior::onTriggerEnter(sos::Entity *other) { tryLaunch(other); }
void JumpPadBehavior::onTriggerStay(sos::Entity *other) { tryLaunch(other); }

// ---------------------------------------------------------------------------
// InteractBeaconBehavior
// ---------------------------------------------------------------------------

InteractBeaconBehavior::InteractBeaconBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
    sos::PropertyBag bag{&props};
    beaconIndex_ = bag.getInt("beaconIndex", 1);
    activeIntensity_ = bag.getFloat("activeIntensity", 9.0f);
    idleIntensity_ = bag.getFloat("idleIntensity", 0.5f);
    audioClip_ = bag.getString("audioClip", "audio/beacon_chime.ogg");
}

void InteractBeaconBehavior::onStart() {
    auto self = entity();
    if (auto *pl = self.tryGet<sos::PointLightComponent>()) {
        pl->intensity = activated_ ? activeIntensity_ : idleIntensity_;
        pl->color = activated_ ? sos::Vec3{0.25f, 0.96f, 0.72f} : sos::Vec3{1.0f, 0.62f, 0.18f};
    }
    if (auto *mc = self.tryGet<sos::MeshComponent>()) {
        mc->tint = activated_ ? sos::Vec3{0.35f, 1.0f, 0.78f} : sos::Vec3{0.95f, 0.55f, 0.22f};
        mc->emission = activated_ ? 2.8f : 0.4f;
    }
}

void InteractBeaconBehavior::toggle() {
    activated_ = !activated_;
    auto self = entity();

    if (auto *pl = self.tryGet<sos::PointLightComponent>()) {
        pl->intensity = activated_ ? activeIntensity_ : idleIntensity_;
        pl->color = activated_ ? sos::Vec3{0.25f, 0.96f, 0.72f} : sos::Vec3{1.0f, 0.62f, 0.18f};
    }
    if (auto *mc = self.tryGet<sos::MeshComponent>()) {
        mc->tint = activated_ ? sos::Vec3{0.35f, 1.0f, 0.78f} : sos::Vec3{0.95f, 0.55f, 0.22f};
        mc->emission = activated_ ? 2.8f : 0.4f;
    }
    if (auto *pt = self.tryGet<sos::ParticleEmitterComponent>())
        pt->emitBurst(42);

    const sos::Vec3 worldPos = scene().worldTransform(self, false).position;
    if (!audioClip_.empty())
        scene().audio.playAt(audioClip_, worldPos, 0.95f, 1.0f, 3.0f, 46.0f, sos::AudioBus::Sfx);

    auto &st = VerticalSliceStateStore::get(&scene());
    st.beaconsActivated += activated_ ? 1 : -1;
    st.beaconsActivated = std::clamp(st.beaconsActivated, 0, st.totalBeacons);
    if (activated_ && !awardedScore_) {
        awardedScore_ = true;
        st.score += 100;
    }
}

// ---------------------------------------------------------------------------
// SentinelAiBehavior
// ---------------------------------------------------------------------------

SentinelAiBehavior::SentinelAiBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
    sos::PropertyBag bag{&props};
    waypoints_.push_back(bag.getVec3("patrolA", {8.f, 2.0f, -8.f}));
    waypoints_.push_back(bag.getVec3("patrolB", {-8.f, 2.0f, -8.f}));
    waypoints_.push_back(bag.getVec3("patrolC", {8.f, 2.0f, 4.f}));
    sightRange_ = bag.getFloat("sightRange", 14.0f);
    patrolSpeed_ = bag.getFloat("patrolSpeed", 3.2f);
    alertSpeed_ = bag.getFloat("alertSpeed", 4.6f);
}

void SentinelAiBehavior::onStart() {
    patrol_.waypoints = waypoints_;
    patrol_.mode = sos::ai::PatrolMode::Loop;
    patrol_.waitTimeSec = 0.25f;
    patrol_.reset();

    fsm_.bind(
        State::Patrol,
        [this]() {
            auto self = entity();
            if (auto *na = self.tryGet<sos::NavAgentComponent>())
                na->maxSpeed = patrolSpeed_;
            if (auto *pl = self.tryGet<sos::PointLightComponent>())
                pl->color = {1.0f, 0.68f, 0.20f};
            if (auto *mc = self.tryGet<sos::MeshComponent>())
                mc->tint = {0.88f, 0.55f, 0.20f};
        },
        [this](double dt) {
            auto self = entity();
            if (auto *na = self.tryGet<sos::NavAgentComponent>())
                patrol_.update(dt, *na);
        });

    fsm_.bind(
        State::Alert,
        [this]() {
            auto self = entity();
            if (auto *na = self.tryGet<sos::NavAgentComponent>())
                na->maxSpeed = alertSpeed_;
            if (auto *pl = self.tryGet<sos::PointLightComponent>())
                pl->color = {1.0f, 0.18f, 0.18f};
            if (auto *mc = self.tryGet<sos::MeshComponent>())
                mc->tint = {0.98f, 0.22f, 0.22f};
            if (auto *pt = self.tryGet<sos::ParticleEmitterComponent>())
                pt->emitBurst(16);
        },
        [this](double) {
            auto self = entity();
            if (auto *na = self.tryGet<sos::NavAgentComponent>(); na && hasLastKnown_)
                na->setDestination(lastKnownPlayer_);
        });

    fsm_.start();
}

void SentinelAiBehavior::onFixedUpdate(double dt) {
    auto self = entity();
    auto &st = VerticalSliceStateStore::get(&scene());

    bool seesHero = false;
    sos::Entity hero = st.heroId ? scene().find(st.heroId) : scene().findByName("Hero");
    if (hero) {
        const sos::Vec3 myPos = scene().worldTransform(self, false).position;
        const sos::Vec3 eyePos = myPos + sos::Vec3{0.f, 1.1f, 0.f};
        const sos::Vec3 heroEye =
            scene().worldTransform(hero, false).position + sos::Vec3{0.f, 1.1f, 0.f};
        const sos::Vec3 fwd = self.transform().forward();
        // Use omni-directional sight cone (fovCos = -1.f) within sightRange so patrol catches hero cleanly
        seesHero = sos::ai::AiPerception::hasLineOfSight(
            scene(), eyePos, heroEye, self.uuid(), hero.uuid(), sightRange_, -1.0f, fwd);
        if (seesHero) {
            lastKnownPlayer_ = scene().worldTransform(hero, false).position;
            hasLastKnown_ = true;
        }
    }

    if (seesHero) {
        fsm_.transitionTo(State::Alert);
    } else if (fsm_.currentState() == State::Alert && fsm_.timeInState() > 3.0) {
        hasLastKnown_ = false;
        fsm_.transitionTo(State::Patrol);
    }

    fsm_.update(dt);
    st.sentinelAlerted = (fsm_.currentState() == State::Alert);
}

// ---------------------------------------------------------------------------
// CrateImpactBehavior
// ---------------------------------------------------------------------------

CrateImpactBehavior::CrateImpactBehavior(const sos::BehaviorRegistry::PropertyMap &props) {
    impactThreshold_ = sos::PropertyBag{&props}.getFloat("impactThreshold", 1.5f);
}

void CrateImpactBehavior::onCollisionEnter(sos::Entity *other, const sos::ContactInfo &info) {
    (void)other;
    auto &st = VerticalSliceStateStore::get(&scene());
    ++st.crateImpacts;
    st.lastCrateImpulse = std::max(st.lastCrateImpulse, info.impulse);
    if (info.impulse >= impactThreshold_) {
        if (auto *pt = entity().tryGet<sos::ParticleEmitterComponent>())
            pt->emitBurst(12);
    }
}

void registerVerticalSliceBehaviors() {}

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "HeroController", vertical_slice::HeroControllerBehavior,
    {{"walkSpeed", "6.5"},
     {"sprintSpeed", "9.5"},
     {"jumpSpeed", "8.0"},
     {"interactRange", "8.5"},
     {"orbitSens", "0.008"}});

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "JumpPad", vertical_slice::JumpPadBehavior,
    {{"launchSpeed", "16.0"}, {"cooldown", "0.35"}, {"audioClip", "audio/jump_pad.ogg"}});

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "InteractBeacon", vertical_slice::InteractBeaconBehavior,
    {{"beaconIndex", "1"},
     {"activeIntensity", "9.0"},
     {"idleIntensity", "0.5"},
     {"audioClip", "audio/beacon_chime.ogg"}});

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "SentinelAi", vertical_slice::SentinelAiBehavior,
    {{"patrolA", "8.0, 2.0, -8.0"},
     {"patrolB", "-8.0, 2.0, -8.0"},
     {"patrolC", "8.0, 2.0, 4.0"},
     {"sightRange", "14.0"},
     {"patrolSpeed", "3.2"},
     {"alertSpeed", "4.6"}});

SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "CrateImpact", vertical_slice::CrateImpactBehavior, {{"impactThreshold", "1.5"}});

} // namespace vertical_slice
