#include "core/FixedClock.hpp"
#include "core/Log.hpp"
#include "ai/NavAgentComponent.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Scene.hpp"
#include "world/ChunkStreamer.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <thread>
#include <vector>

using namespace sos;

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
bool finiteVec(Vec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

struct SimScene final : Scene {
    void build() override {}
};

void testB05MathAndTransform() {
    // Zero-length / NaN quaternions must not produce NaN in quatToEuler or slerp
    Quat zeroQ{0.f, 0.f, 0.f, 0.f};
    Quat nanQ{std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f, 0.f};
    require(finiteVec(quatToEuler(zeroQ)), "quatToEuler(zero) produced NaN");
    require(finiteVec(quatToEuler(nanQ)), "quatToEuler(NaN) produced NaN");
    Quat sl1 = slerp(zeroQ, Quat{1.f, 0.f, 0.f, 0.f}, 0.5f);
    Quat sl2 = slerp(nanQ, Quat{1.f, 0.f, 0.f, 0.f}, 0.5f);
    require(std::isfinite(sl1.w) && std::isfinite(sl1.x) && std::isfinite(sl1.y) && std::isfinite(sl1.z),
            "slerp(zero) produced NaN");
    require(std::isfinite(sl2.w) && std::isfinite(sl2.x) && std::isfinite(sl2.y) && std::isfinite(sl2.z),
            "slerp(NaN) produced NaN");

    // Degenerate smooth(lo, hi, v) with lo == hi must not divide by zero
    double sd0 = smooth(5.0, 5.0, 4.0);
    double sd1 = smooth(5.0, 5.0, 5.0);
    float sf0 = smooth(5.0f, 5.0f, 4.0f);
    float sf1 = smooth(5.0f, 5.0f, 6.0f);
    require(std::isfinite(sd0) && sd0 == 0.0 && std::isfinite(sd1) && sd1 == 1.0,
            "smooth(double) degenerate range failed");
    require(std::isfinite(sf0) && sf0 == 0.0f && std::isfinite(sf1) && sf1 == 1.0f,
            "smooth(float) degenerate range failed");

    // Unified right-handed CCW +Y yaw convention: +90 deg CCW around +Y maps (0,0,-1)->(-1,0,0) and (1,0,0)->(0,0,-1)
    TransformComponent tr;
    tr.rotation = {0.f, float(pi / 2.0), 0.f};
    tr.scale = {2.f, 3.f, 4.f};
    Quat qEuler = eulerToQuat(tr.rotation);
    Vec3 expectedFwd = rotateVec(qEuler, Vec3{0.f, 0.f, -1.f});
    Vec3 expectedRight = rotateVec(qEuler, Vec3{1.f, 0.f, 0.f});
    require(length(tr.forward() - expectedFwd) < 1e-5f,
            "TransformComponent::forward() disagrees with eulerToQuat CCW");
    require(length(tr.right() - expectedRight) < 1e-5f,
            "TransformComponent::right() disagrees with eulerToQuat CCW");
    WorldTransform wt = tr.toWorld();
    const glm::mat3 m = glm::mat3_cast(qEuler);
    require(length(wt.col0 - m[0] * 2.f) < 1e-5f &&
                length(wt.col1 - m[1] * 3.f) < 1e-5f &&
                length(wt.col2 - m[2] * 4.f) < 1e-5f,
            "TransformComponent::toWorld() disagrees with eulerToQuat basis");

    // orientation overrides Euler rotation in forward(), right(), and toWorld()
    TransformComponent trQuat;
    trQuat.rotation = {0.f, 0.f, 0.f};
    trQuat.orientation = quatFromAxisAngle({0.f, 1.f, 0.f}, float(pi / 2.0));
    require(length(trQuat.forward() - Vec3{-1.f, 0.f, 0.f}) < 1e-5f,
            "TransformComponent::forward() ignores orientation");
    require(length(trQuat.right() - Vec3{0.f, 0.f, -1.f}) < 1e-5f,
            "TransformComponent::right() ignores orientation");

    // safeNormalize, localRotationQuat, WorldTransform::extractScale and extractRotation
    Quat snZero = safeNormalize(zeroQ);
    Quat snNan = safeNormalize(nanQ);
    require(std::abs(snZero.w - 1.f) < 1e-6f && length(Vec3{snZero.x, snZero.y, snZero.z}) < 1e-6f,
            "safeNormalize(zero) must return identity");
    require(std::abs(snNan.w - 1.f) < 1e-6f && length(Vec3{snNan.x, snNan.y, snNan.z}) < 1e-6f,
            "safeNormalize(NaN) must return identity");
    require(length(wt.extractScale() - Vec3{2.f, 3.f, 4.f}) < 1e-5f,
            "WorldTransform::extractScale failed");
    Quat exRot = wt.extractRotation();
    require(length(rotateVec(exRot, {0.f, 0.f, -1.f}) - expectedFwd) < 1e-5f,
            "WorldTransform::extractRotation failed");
    WorldTransform degenWt{Vec3{1.f, 2.f, 3.f}, Vec3{0.f}, Vec3{0.f, 1.f, 0.f}, Vec3{0.f, 0.f, 1.f}};
    Quat degenRot = degenWt.extractRotation();
    require(std::abs(degenRot.w - 1.f) < 1e-6f && std::isfinite(degenRot.w),
            "WorldTransform::extractRotation zero-scale fallback failed");
    require(std::abs(dot(trQuat.localRotationQuat(), *trQuat.orientation)) > 0.9999f,
            "localRotationQuat() failed");
}

void testB13InactiveEntityLifecycle() {
    SimScene sc;
    auto parent = sc.spawnWithId(100, "Parent", {10.f, 0.f, 0.f});
    auto child = sc.spawnWithId(101, "Child", {0.f, 2.f, 0.f});
    auto other = sc.spawnWithId(102, "Other", {5.f, 0.f, 0.f});
    require(other.valid(), "Other entity should be valid");
    child.setParent(100);

    // Deactivate parent via TagComponent::active
    parent.get<TagComponent>().active = false;
    require(parent.valid() && parent.alive() && !parent.active(),
            "Inactive entity must still be valid()/alive() but !active()");
    require(sc.find(100).valid() && sc.find(100).id() == 100,
            "Scene::find() must return inactive entity");
    require(!sc.findByName("Parent").valid(),
            "Scene::findByName() skips inactive by default");
    require(sc.findByName("Parent", true).valid() && sc.findByName("Parent", true).id() == 100,
            "Scene::findByName(..., true) must find inactive entity");

    // Active child under inactive parent must NOT teleport to origin
    Vec3 childWorld = sc.worldTransform(child).position;
    require(length(childWorld - Vec3{10.f, 2.f, 0.f}) < 1e-5f,
            "worldTransform() teleported active child under inactive parent");

    // Inactive child can be reparented
    child.get<TagComponent>().active = false;
    child.setParent(102);
    require(child.parentId() == 102, "Inactive child could not be reparented");
    child.setParent(100);
    require(child.parentId() == 100, "Inactive child could not be reparented back");

    // Inactive parent can be destroyed (including subtree) and ID reused after compaction
    parent.destroy();
    require(!sc.find(100).valid() && !sc.find(101).valid(),
            "destroySubtree() must hide pending-destroy entities from find()");
    sc.tick(0.0, {});
    require(sc.entities().size() == 1 && sc.entities()[0].id() == 102,
            "Inactive destroyed subtree was not compacted");
    auto respawned = sc.spawnWithId(100, "Respawned", {});
    require(respawned.valid() && respawned.id() == 100,
            "Could not reuse ID after destroying inactive entity");
}

void testB18ThreadSafeLogging() {
    Log::clearEntries();
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([t]() {
            for (int i = 0; i < 40; ++i) {
                if ((i + t) % 10 == 0)
                    Log::init("SimTest");
                Log::info("concurrent log message");
                if ((i + t) % 17 == 0)
                    Log::shutdown();
            }
        });
    }
    for (auto &th : threads)
        th.join();
    Log::init("SimTest");
    Log::info("post-stress log");
    require(!Log::recentEntries().empty(), "Logger failed after concurrent stress");
}

void testB17FixedInputLatching() {
    struct InputRecorder final : Behavior {
        int fixedJumpCount = 0;
        int fixedFireCount = 0;
        int fixedInteractCount = 0;
        int fixedEpochCount = 0;
        int fixedCamToggleCount = 0;
        int fixedMouseLeftPressedCount = 0;
        int fixedDashPressedCount = 0;
        int fixedDashReleasedCount = 0;

        void onFixedUpdate(double) override {
            const auto &in = scene().input;
            if (in.jump) ++fixedJumpCount;
            if (in.fire) ++fixedFireCount;
            if (in.interact) ++fixedInteractCount;
            if (in.epoch) ++fixedEpochCount;
            if (in.cameraToggle) ++fixedCamToggleCount;
            if (in.mouseLeft.pressed) ++fixedMouseLeftPressedCount;
            if (in.actionPressed("Dash")) ++fixedDashPressedCount;
            if (in.actionReleased("Dash")) ++fixedDashReleasedCount;
        }
    };

    SimScene sc;
    auto e = sc.spawn("InputProbe");
    auto &rec = e.attach<InputRecorder>();

    // Frame 1 at 120 Hz (dt < 1/60): 0 fixed steps execute on this frame!
    GameInput f1;
    f1.jump = true;
    f1.fire = true;
    f1.interact = true;
    f1.epoch = true;
    f1.cameraToggle = true;
    f1.mouseLeft.pressed = true;
    f1.actions["Dash"] = {true, true, true};
    sc.tick(1.0 / 120.0, f1);
    require(rec.fixedJumpCount == 0, "Expected 0 fixed steps on first 120 Hz frame");

    // Frame 2 at 120 Hz: fixed step executes with empty GameInput — latched edges MUST fire!
    sc.tick(1.0 / 120.0, GameInput{});
    require(rec.fixedJumpCount == 1 && rec.fixedFireCount == 1 && rec.fixedInteractCount == 1 &&
                rec.fixedEpochCount == 1 && rec.fixedCamToggleCount == 1 &&
                rec.fixedMouseLeftPressedCount == 1 && rec.fixedDashPressedCount == 1 &&
                rec.fixedDashReleasedCount == 1,
            "Latched input edges dropped across >60 FPS frame");

    // Frame 3 with 2 fixed substeps: one press must NOT double-fire across substeps!
    GameInput f3;
    f3.jump = true;
    sc.tick(FixedClock::step * 2.1, f3);
    require(rec.fixedJumpCount == 2, "One press double-fired across multiple fixed substeps");
}

void testSceneLifecycleAndInterpolation() {
    // 1. FixedClock guards against NaN / negative dt
    {
        FixedClock clk;
        int steps = 0;
        clk.advance(std::numeric_limits<double>::quiet_NaN(), [&](double) { ++steps; });
        clk.advance(-0.5, [&](double) { ++steps; });
        clk.advance(std::numeric_limits<double>::infinity(), [&](double) { ++steps; });
        require(steps == 0 && std::isfinite(clk.alpha()) && clk.alpha() == 0.0,
                "FixedClock poisoned by non-finite or negative dt");
    }

    // 2. Child without RigidBodyComponent attached to moving RigidBody parent interpolates smoothly
    {
        SimScene sc;
        auto parent = sc.spawn("ParentBody", {0.f, 10.f, 0.f});
        parent.emplace<RigidBodyComponent>(RigidBodyComponent{{6.f, 0.f, 0.f}, 1.f, 0.f});
        auto child = sc.spawn("Weapon", {0.f, 1.f, 0.f});
        child.setParent(parent.id());

        sc.tick(FixedClock::step * 1.5, {});
        const auto &ptr = parent.transform();
        WorldTransform childInterp = sc.worldTransform(child, true);
        require(childInterp.position.x > ptr.previousPosition.x + 1e-4f &&
                    childInterp.position.x < ptr.position.x - 1e-4f,
                "Child without RigidBody did not inherit parent interpolation");
    }

    // 3. CharacterControllerComponent and NavAgentComponent snapshot & interpolate
    {
        SimScene sc;
        auto ch = sc.spawn("Char", {0.f, 0.5f, 0.f});
        ch.emplace<CharacterControllerComponent>().wishVelocity = {4.f, 0.f, 0.f};
        auto ag = sc.spawn("Agent", {0.f, 0.f, 0.f});
        ag.emplace<NavAgentComponent>();
        sc.tick(FixedClock::step * 1.5, {});
        require(ch.transform().hasPrevious && ag.transform().hasPrevious,
                "CharacterController/NavAgent did not snapshot transform for interpolation");
    }

    // 4. updateWorldTransforms() must NOT double-bump worldVersion on clean entities
    {
        SimScene sc;
        auto e = sc.spawn("Static", {1.f, 2.f, 3.f});
        sc.updateWorldTransforms();
        auto v1 = e.worldVersion();
        sc.updateWorldTransforms();
        auto v2 = e.worldVersion();
        require(v1 == 1 && v2 == v1, "updateWorldTransforms() bumped worldVersion on clean entity");
    }

    // 5. Destroying one entity in onUpdate/onFixedUpdate does NOT abort remaining entities;
    //    attaching new behaviors inside callbacks does NOT UAF.
    {
        struct ExtraBehavior final : Behavior {
            int *extraRuns = nullptr;
            explicit ExtraBehavior(int *r) : extraRuns(r) {}
            void onUpdate(double) override { ++(*extraRuns); }
        };
        struct MutatorAndKiller final : Behavior {
            bool killSelf = false;
            int *runs = nullptr;
            int *extraRuns = nullptr;
            MutatorAndKiller(bool k, int *r, int *er = nullptr)
                : killSelf(k), runs(r), extraRuns(er) {}
            void onUpdate(double) override {
                ++(*runs);
                if (extraRuns) {
                    auto *er = extraRuns;
                    extraRuns = nullptr;
                    // Force vector reallocation by attaching several behaviors
                    for (int i = 0; i < 8; ++i)
                        entity().attach<ExtraBehavior>(er);
                }
                if (killSelf)
                    entity().destroy();
            }
            void onFixedUpdate(double) override { ++(*runs); }
        };

        SimScene sc;
        int runsA = 0, runsB = 0, extraRuns = 0;
        sc.spawn("A").attach<MutatorAndKiller>(true, &runsA, &extraRuns);
        sc.spawn("B").attach<MutatorAndKiller>(false, &runsB);
        sc.tick(FixedClock::step, {});
        require(runsA >= 1 && runsB >= 2,
                "Destroying entity A in onUpdate aborted updates for entity B");
    }

    // 6. Scene::clear() resets lighting, rig, procedural, terrain, latched input, and audio state
    //    while preserving attached IAudioBackend*
    {
        struct DummyAudio final : IAudioBackend {
            int stopAllCalls = 0;
            std::uint64_t playOneShot(std::string_view, float, float, AudioBus) override { return 0; }
            std::uint64_t playAt(std::string_view, const Vec3 &, float, float, float, float,
                                 AudioBus) override {
                return 0;
            }
            void playMusic(std::string_view, float, float) override {}
            void stopMusic(float) override {}
            void setMusicVolume(float) override {}
            void setBusVolume(AudioBus, float) override {}
            void setBusMuted(AudioBus, bool) override {}
            void stopAll(float, bool) override { ++stopAllCalls; }
            void sync(Scene &, double, bool, const Vec3 &, const Vec3 &, const Vec3 &) override {}
        } dummyAudio;

        SimScene sc;
        sc.audio.attach(&dummyAudio);
        sc.audio.setReverb(ReverbPreset::Hall);
        sc.audio.setBusVolume(AudioBus::Music, 0.25f);
        sc.lighting.sunIntensity = 9.9f;
        sc.rig.camera.position = {42.f, 42.f, 42.f};
        sc.enableWorld({}, 1, 1);
        GameInput latched;
        latched.jump = true;
        sc.tick(1.0 / 120.0, latched); // Latch jump without consuming fixed step

        sc.clear();
        require(sc.audio.engine() == &dummyAudio && dummyAudio.stopAllCalls >= 1,
                "Scene::clear() lost attached audio backend or failed to stop audio");
        require(sc.audio.reverb() == ReverbPreset::None &&
                    std::abs(sc.audio.busVolume(AudioBus::Music) - 1.f) < 1e-5f,
                "Scene::clear() did not reset SceneAudio settings");
        require(std::abs(sc.lighting.sunIntensity - SceneLighting{}.sunIntensity) < 1e-5f,
                "Scene::clear() did not reset lighting");
        require(length(sc.rig.camera.position - CameraRig{}.camera.position) < 1e-5f,
                "Scene::clear() did not reset rig");
        require(!sc.procedural && sc.terrain.residents().empty(),
                "Scene::clear() did not reset procedural/terrain");

        // Ensure latched jump from before clear() does NOT fire after clear()
        struct JumpCheck final : Behavior {
            bool sawJump = false;
            void onFixedUpdate(double) override {
                if (scene().input.jump)
                    sawJump = true;
            }
        };
        auto jcEnt = sc.spawn("JumpCheck");
        auto &jc = jcEnt.attach<JumpCheck>();
        sc.tick(FixedClock::step, GameInput{});
        require(!jc.sawJump, "Scene::clear() did not clear latchedFixedInput_");
    }
}
} // namespace

int main() {
    try {
        WorldState world;
        TemporalEngine time;
        ChunkStreamer streamer{world, time, 1, 2};

        unsigned loads = 0, unloads = 0;
        Subscription loaded = world.loaded.observe([&](const OnChunkLoaded &) { ++loads; });
        Subscription unloaded = world.unloaded.observe([&](const OnChunkUnloaded &) { ++unloads; });

        auto settle = [&](Vec3 focus) {
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            Coord center = locate(focus.x, focus.z);
            for (;;) {
                streamer.setFocus(focus);
                require(streamer.update(1.0 / 60.0) <= 2, "Publication budget exceeded");
                require(world.residents().size() <= 25, "Resident bound exceeded");
                bool ready = true;
                for (int z = -1; z <= 1; ++z)
                    for (int x = -1; x <= 1; ++x) {
                        auto c = world.find({center.x + x, center.z + z});
                        ready &= c && c->epoch == time.epoch();
                    }
                if (ready)
                    break;
                require(std::chrono::steady_clock::now() < deadline, "Streaming deadline exceeded");
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        };

        settle({0, 0, 0});
        require(loads >= 9, "Initial stream did not load 3x3 chunks");

        SimScene scene;
        Entity floor = scene.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{40.f, 0.5f, 40.f});

        Entity player = scene.spawn("Player", {0, 0.5f, 0});
        auto &cc = player.emplace<CharacterControllerComponent>();
        cc.wishVelocity = {3.5f, 0.0f, 1.5f};

        for (int i = 0; i < 60; ++i) {
            scene.tick(1.0 / 60.0, {});
            require(finiteVec(player.transform().position), "Non-finite character position");
        }
        require(cc.grounded && player.transform().position.x > 1.0f,
                "CharacterController did not advance cleanly");

        settle({80, 0, 0});
        require(unloads > 0, "ChunkStreamer did not evict distant chunks");

        testB05MathAndTransform();
        testB13InactiveEntityLifecycle();
        testB18ThreadSafeLogging();
        testB17FixedInputLatching();
        testSceneLifecycleAndInterpolation();

        std::cout << "PASS headless simulation + Wave A1 regression suite, loads=" << loads
                  << " unloads=" << unloads << '\n';
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
