#include "physics/JoltWorld.hpp"
#include "render/DebugDraw.hpp"
#include "scene/Behavior.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace sos;

namespace {
struct PhysTestScene final : Scene {
    void build() override {}
};

void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
} // namespace

int main() try {
    // 1. Gravity drop & bounce onto static floor
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        {
            ColliderComponent c;
            c.shape = Shape::Box;
            c.half = {20.f, 0.5f, 20.f};
            c.layer = PhysicsLayer::World;
            floor.emplace<ColliderComponent>(c);
        }

        Entity ball = s.spawn("Ball", {0, 4.0f, 0});
        ball.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.5});
        {
            RigidBodyComponent rb;
            rb.motion = MotionType::Dynamic;
            rb.restitution = 0.5;
            ball.emplace<RigidBodyComponent>(rb);
        }

        GameInput gi{};
        for (int i = 0; i < 120; ++i)
            s.tick(1.0 / 60.0, gi);

        check(ball.transform().position.y >= 0.40f && ball.transform().position.y <= 0.65f,
              "Dynamic sphere lands and rests on static Jolt floor");

        // Spatial queries & layer filtering
        auto hit = s.physics->raycast(s, Ray{{0, 5, 0}, {0, -1, 0}}, 20.0, PhysicsLayer::World);
        check(hit && hit->entity == floor.id() && std::abs(hit->point.y) < 0.05f,
              "JoltWorld::raycast layer mask filters to World floor");

        auto sweep = s.physics->sphereCast(s, Ray{{0, 5, 0}, {0, -1, 0}}, 0.25, 20.0);
        check(sweep && sweep->entity == ball.id(), "JoltWorld::sphereCast hits dynamic sphere");

        auto ovSph = s.physics->overlapSphere(s, {0, 0.5f, 0}, 1.0);
        check(!ovSph.empty(), "JoltWorld::overlapSphere finds overlapping bodies");

        auto ovBox = s.physics->overlapBox(s, {0, 0.5f, 0}, {1.0f, 1.0f, 1.0f});
        check(!ovBox.empty(), "JoltWorld::overlapBox finds overlapping bodies");

        DebugDraw dbg;
        s.physics->drawDebug(dbg, {0, 2, 6});
        check(!dbg.empty(), "JoltDebugDraw emits collider wireframes");
    }

    // 2. Collision & Trigger callbacks (thread-safe JoltContactListener -> main thread)
    {
        struct ProbeBehavior final : Behavior {
            int *colEnter;
            int *trigEnter;
            ProbeBehavior(int *c, int *t) : colEnter(c), trigEnter(t) {}
            void onCollisionEnter(Entity *) override { ++(*colEnter); }
            void onTriggerEnter(Entity *) override { ++(*trigEnter); }
        };

        PhysTestScene s;
        int colEnter = 0, trigEnter = 0;

        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{10.f, 0.5f, 10.f});

        Entity sensor = s.spawn("Sensor", {0, 1.5f, 0});
        {
            ColliderComponent c;
            c.shape = Shape::Box;
            c.half = {2.f, 0.5f, 2.f};
            c.isTrigger = true;
            sensor.emplace<ColliderComponent>(c);
            sensor.attach<ProbeBehavior>(&colEnter, &trigEnter);
        }

        Entity actor = s.spawn("Actor", {0, 3.0f, 0});
        actor.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.4});
        actor.emplace<RigidBodyComponent>();
        actor.attach<ProbeBehavior>(&colEnter, &trigEnter);

        GameInput gi{};
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, gi);

        check(trigEnter >= 1, "Jolt trigger volume invokes Behavior::onTriggerEnter");
        check(colEnter >= 1, "Jolt solid contact invokes Behavior::onCollisionEnter");
    }

    // 3. 1:1 TerrainAsset (64x64) HeightFieldShape + FLT_MAX hole + live SetHeights sculpt
    {
        PhysTestScene s;
        Entity tEnt = s.spawn("Terrain", {0, 0, 0});
        TerrainComponent tc;
        tc.asset = TerrainAsset::createFlat(64, 1.0f);
        tEnt.emplace<TerrainComponent>(tc);

        // Punch a hole at cell (10, 10) -> local roughly (-21.5, -21.5)
        tc.asset->setCellHole(10, 10, true);
        tc.asset->setCellHole(11, 10, true);
        tc.asset->setCellHole(10, 11, true);
        tc.asset->setCellHole(11, 11, true);
        tc.asset->markDirtyRect(10, 10, 11, 11);

        Entity solidBox = s.spawn("SolidBox", {0.0f, 3.0f, 0.0f});
        solidBox.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        solidBox.emplace<RigidBodyComponent>();

        Vec3 holePos = tc.asset->gridToLocal(10, 10);
        Entity holeBall = s.spawn("HoleBall", {holePos.x + 0.5f, 2.0f, holePos.z + 0.5f});
        holeBall.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.3});
        holeBall.emplace<RigidBodyComponent>();

        GameInput gi{};
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, gi);

        check(solidBox.transform().position.y >= 0.4f && solidBox.transform().position.y <= 0.65f,
              "Box rests on 1:1 64x64 Jolt HeightFieldShape");
        check(holeBall.transform().position.y < -2.0f,
              "FLT_MAX hole sample allows dynamic sphere to fall through terrain");

        // Live SetHeights bump under a fresh dropped box
        for (int z = 30; z <= 34; ++z)
            for (int x = 30; x <= 34; ++x)
                tc.asset->setHeightAt(x, z, 2.5f);
        tc.asset->markDirtyRect(30, 30, 34, 34);

        Entity bumpBox = s.spawn("BumpBox", {0.0f, 5.0f, 0.0f});
        bumpBox.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        bumpBox.emplace<RigidBodyComponent>();
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, gi);

        check(bumpBox.transform().position.y >= 2.8f,
              "Live HeightFieldShape::SetHeights updates collision surface without rebuild");
    }

    // 4. JPH::CharacterVirtual (CharacterControllerComponent) walk & jump
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{30.f, 0.5f, 30.f});

        Entity player = s.spawn("Player", {0, 0.2f, 0});
        auto &cc = player.emplace<CharacterControllerComponent>();
        cc.wishVelocity = {4.0f, 0.0f, 0.0f};

        GameInput gi{};
        for (int i = 0; i < 30; ++i)
            s.tick(1.0 / 60.0, gi);

        check(player.transform().position.x > 1.5f && cc.grounded,
              "CharacterVirtual walks smoothly along floor and reports grounded");

        cc.jumpRequested = true;
        for (int i = 0; i < 8; ++i)
            s.tick(1.0 / 60.0, gi);
        check(player.transform().position.y > 0.3f,
              "CharacterVirtual jump lifts character upward");
    }

    // 5. B05: WorldTransform rotation/scale extraction (Euler yaw consistency & parent hierarchies) + parent-local writeback
    {
        PhysTestScene s;
        // 5a. Euler yaw consistency: Jolt collider orientation must match scene.worldTransform(e, false)
        Entity wall = s.spawn("EulerWall", {0, 1.0f, 0});
        wall.transform().rotation = {0.f, float(pi / 4.0), 0.f};
        wall.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {3.0f, 1.0f, 0.2f}, 0.5, 0.0, false,
                                                          PhysicsLayer::World, PhysicsLayer::All});
        WorldTransform wtWall = s.worldTransform(wall, false);
        Vec3 expectedPt = wtWall.transformPoint({2.0f, 0.0f, 0.0f});
        auto hitEuler = s.physics->raycast(s, Ray{{expectedPt.x, 1.0f, 5.0f}, {0, 0, -1}}, 12.0, PhysicsLayer::World);
        check(hitEuler && hitEuler->entity == wall.id() && std::abs(hitEuler->point.z - expectedPt.z) < 0.45f,
              "B05: Jolt collider rotation matches Scene::worldTransform for Euler yaw");

        // 5b. Parent rotation + scale propagates to child collider
        Entity parent = s.spawn("Parent", {10.f, 0.f, 0.f});
        parent.transform().orientation = eulerToQuat({0.f, float(pi / 2.0), 0.f}); // +X -> -Z
        parent.transform().scale = {2.0f, 1.0f, 2.0f};
        Entity child = s.spawn("Child", {2.0f, 0.f, 0.f}); // world = (10, 0, -4)
        child.setParent(parent.uuid());
        child.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1.0f, 0.5f, 0.2f}, 0.5, 0.0, false,
                                                           PhysicsLayer::World, PhysicsLayer::All});
        s.physics->syncBodies(s);
        // Rotated 90 deg and scaled 2x: world half extents are X = 0.4, Z = 2.0
        auto hitScaledZ = s.physics->raycast(s, Ray{{10.0f, 3.0f, -5.5f}, {0, -1, 0}}, 6.0, PhysicsLayer::World);
        auto missSideX = s.physics->raycast(s, Ray{{11.0f, 3.0f, -4.0f}, {0, -1, 0}}, 6.0, PhysicsLayer::World);
        check(hitScaledZ && hitScaledZ->entity == child.id() && !missSideX,
              "B05: Parent rotation and scale propagate into child Jolt shape and pose");

        // 5c. Dynamic body & CharacterVirtual parent-local writebacks
        Entity dynParent = s.spawn("DynParent", {5.0f, 10.0f, 0.0f});
        dynParent.transform().orientation = eulerToQuat({0.f, float(pi / 2.0), 0.f});
        Entity dynChild = s.spawn("DynChild", {1.0f, 0.0f, 0.0f}); // world = (5, 10, -1)
        dynChild.setParent(dynParent.uuid());
        dynChild.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.3});
        dynChild.emplace<RigidBodyComponent>();

        Entity charParent = s.spawn("CharParent", {20.0f, 0.0f, 0.0f});
        Entity charFloor = s.spawn("CharFloor", {20.0f, -0.5f, 0.0f});
        charFloor.emplace<ColliderComponent>(Shape::Box, Vec3{10.f, 0.5f, 10.f});
        Entity charChild = s.spawn("CharChild", {1.0f, 0.1f, 0.0f}); // world = (21, 0.1, 0)
        charChild.setParent(charParent.uuid());
        auto &cc = charChild.emplace<CharacterControllerComponent>();
        cc.wishVelocity = {3.0f, 0.0f, 0.0f};

        GameInput gi{};
        for (int i = 0; i < 15; ++i)
            s.tick(1.0 / 60.0, gi);

        Vec3 dynWorld = s.worldTransform(dynChild, false).position;
        check(std::abs(dynWorld.x - 5.0f) < 0.05f && std::abs(dynWorld.z - (-1.0f)) < 0.05f &&
                  dynWorld.y < 9.8f && std::abs(dynChild.transform().position.x - 1.0f) < 0.05f,
              "B05: Dynamic child writes back parent-local position without jumping");

        Vec3 charWorld = s.worldTransform(charChild, false).position;
        check(charWorld.x > 21.3f && std::abs(charChild.transform().position.x - (charWorld.x - 20.0f)) < 0.05f,
              "B05: CharacterVirtual child writes back parent-local position");
    }

    // 6. B06: Dynamic velocity sync, motion type switch, property sync, and kinematic MoveKinematic
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{30.f, 0.5f, 30.f});

        // 6a. External rb->velocity assignment (ThirdPersonMover / JumpPad / ScriptAction::SetVelocity)
        Entity mover = s.spawn("Mover", {0, 5.0f, 0});
        mover.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.4});
        auto &mrb = mover.emplace<RigidBodyComponent>();
        mrb.gravity = 0.0;
        GameInput gi{};
        for (int i = 0; i < 3; ++i)
            s.tick(1.0 / 60.0, gi);
        mover.get<RigidBodyComponent>().velocity = {6.0f, 0.0f, 0.0f};
        for (int i = 0; i < 30; ++i)
            s.tick(1.0 / 60.0, gi);
        check(mover.transform().position.x > 2.5f,
              "B06: Writing rb->velocity after body creation drives Jolt linear velocity");

        // 6b. MotionType change Static -> Dynamic + gravity/mass sync
        Entity sw = s.spawn("SwitchBody", {0, 6.0f, -4.0f});
        sw.emplace<ColliderComponent>(Shape::Box, Vec3{0.4f, 0.4f, 0.4f});
        auto &srb = sw.emplace<RigidBodyComponent>();
        srb.motion = MotionType::Static;
        for (int i = 0; i < 5; ++i)
            s.tick(1.0 / 60.0, gi);
        check(std::abs(sw.transform().position.y - 6.0f) < 1e-4f,
              "B06: Static RigidBody stays stationary");
        sw.get<RigidBodyComponent>().motion = MotionType::Dynamic;
        for (int i = 0; i < 30; ++i)
            s.tick(1.0 / 60.0, gi);
        check(sw.transform().position.y < 5.0f,
              "B06: Switching MotionType Static -> Dynamic drops body under gravity");

        // 6c. Kinematic MoveKinematic pushes dynamic body cleanly (and stops when target stops)
        Entity pusher = s.spawn("Pusher", {-2.0f, 0.5f, 4.0f});
        pusher.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        auto &prb = pusher.emplace<RigidBodyComponent>();
        prb.motion = MotionType::Kinematic;

        Entity crate = s.spawn("Crate", {0.0f, 0.5f, 4.0f});
        crate.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        crate.emplace<RigidBodyComponent>();

        for (int i = 0; i < 10; ++i)
            s.tick(1.0 / 60.0, gi);
        for (int i = 0; i < 30; ++i) {
            pusher.transform().position.x += 0.10f;
            s.tick(1.0 / 60.0, gi);
        }
        check(crate.transform().position.x > 0.8f,
              "B06: Kinematic body uses MoveKinematic to push dynamic crate");
    }

    // 7. B07: CharacterVirtual inner body -> triggers, raycast, char-vs-char, teleport
    {
        struct TrigProbe final : Behavior {
            int *enterCount;
            int *stayCount;
            int *exitCount;
            TrigProbe(int *en, int *st, int *ex) : enterCount(en), stayCount(st), exitCount(ex) {}
            void onTriggerEnter(Entity *) override { ++(*enterCount); }
            void onTriggerStay(Entity *) override { ++(*stayCount); }
            void onTriggerExit(Entity *) override { ++(*exitCount); }
        };

        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{40.f, 0.5f, 40.f});

        int trigEnter = 0, trigStay = 0, trigExit = 0;
        Entity pad = s.spawn("JumpPad", {2.0f, 0.5f, 0.0f});
        {
            ColliderComponent c;
            c.shape = Shape::Box;
            c.half = {1.0f, 0.8f, 1.0f};
            c.isTrigger = true;
            pad.emplace<ColliderComponent>(c);
            pad.attach<TrigProbe>(&trigEnter, &trigStay, &trigExit);
        }

        Entity player = s.spawn("Player", {-1.0f, 0.1f, 0.0f});
        auto &cc = player.emplace<CharacterControllerComponent>();
        cc.wishVelocity = {5.0f, 0.0f, 0.0f};

        // Raycast hits CharacterVirtual inner body!
        s.physics->syncBodies(s);
        auto charHit = s.physics->raycast(s, Ray{{-5.0f, 0.9f, 0.0f}, {1.0f, 0.0f, 0.0f}}, 10.0);
        check(charHit && charHit->entity == player.id(),
              "B07: JoltWorld::raycast hits CharacterVirtual via inner body");

        GameInput gi{};
        for (int i = 0; i < 80; ++i)
            s.tick(1.0 / 60.0, gi);
        check(trigEnter >= 1 && trigStay >= 1 && trigExit >= 1,
              "B07: CharacterVirtual fires onTriggerEnter/Stay/Exit when walking through trigger");

        // Teleport CharacterVirtual via e.transform().position
        player.transform().position = {-12.0f, 0.1f, 0.0f};
        cc.wishVelocity = {};
        s.tick(1.0 / 60.0, gi);
        check(player.transform().position.x < -11.5f,
              "B07: External transform teleport moves CharacterVirtual position");

        // Character-vs-Character collision blocks pass-through
        Entity npcA = s.spawn("NpcA", {-1.5f, 0.1f, 8.0f});
        npcA.emplace<CharacterControllerComponent>().wishVelocity = {4.0f, 0.0f, 0.0f};
        Entity npcB = s.spawn("NpcB", {1.5f, 0.1f, 8.0f});
        npcB.emplace<CharacterControllerComponent>().wishVelocity = {-4.0f, 0.0f, 0.0f};
        for (int i = 0; i < 60; ++i)
            s.tick(1.0 / 60.0, gi);
        check(npcA.transform().position.x < npcB.transform().position.x - 0.5f,
              "B07: CharacterVirtual instances collide and block each other");
    }

    // 8. B11: Non-square/odd TerrainAsset, hole preservation, layer filtering, binary sanitization
    {
        PhysTestScene s;
        Entity tEnt = s.spawn("NonSquareTerrain", {0, 0, 0});
        TerrainComponent tc;
        tc.asset = std::make_shared<TerrainAsset>();
        tc.asset->reset(65, 33, 1.0f); // non-square AND odd dimensions!
        // Elevate vertices around (5,5) to 3.0m, punch hole at (5,5), verify heights stay 3.0m
        for (int z = 4; z <= 6; ++z)
            for (int x = 4; x <= 6; ++x)
                tc.asset->setHeightAt(x, z, 3.0f);
        tc.asset->setCellHole(5, 5, true);
        check(std::abs(tc.asset->heights[5u * 65u + 5u] - 3.0f) < 1e-5f,
              "B11: setCellHole does not corrupt vertex height in heights[]");
        tc.asset->setCellHole(5, 5, false);
        check(std::abs(tc.asset->heightAt(5, 5) - 3.0f) < 1e-5f,
              "B11: Un-holing cell preserves original vertex elevation");
        tc.asset->markDirtyRect(4, 4, 6, 6);

        tc.layer = PhysicsLayer::Enemy;
        tEnt.emplace<TerrainComponent>(tc);

        Entity drop = s.spawn("DropBox", {0.0f, 3.0f, 0.0f});
        drop.emplace<ColliderComponent>(Shape::Box, Vec3{0.4f, 0.4f, 0.4f});
        drop.emplace<RigidBodyComponent>();
        GameInput gi{};
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, gi);
        check(drop.transform().position.y >= 0.3f && drop.transform().position.y <= 0.6f,
              "B11: Non-square/odd 65x33 terrain builds safe Jolt HeightFieldShape");

        check(!s.physics->raycast(s, Ray{{0, 10, 0}, {0, -1, 0}}, 20.0, PhysicsLayer::World),
              "B11: Terrain raycast respects TerrainComponent::layer (World mask misses Enemy terrain)");
        auto tHit = s.physics->raycast(s, Ray{{0, 10, 0}, {0, -1, 0}}, 20.0, PhysicsLayer::Enemy);
        check(tHit && tHit->entity == tEnt.id(),
              "B11: Terrain raycast hits when TerrainComponent::layer matches mask");
    }

    // 9. Query sync removal, overlapBox tiny extents, sleeping grounded, subshape deduplication
    {
        PhysTestScene s;
        Entity box = s.spawn("QueryBox", {0, 0, -5});
        box.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        s.physics->syncBodies(s);

        // Move without syncing -> raycast must NOT call syncBodies() on populated world
        box.transform().position = {0, 0, -12};
        auto hitOld = s.physics->raycast(s, Ray{{0, 0, 0}, {0, 0, -1}}, 20.0);
        check(hitOld && hitOld->distance < 6.0,
              "Query sync removal: raycast on populated world does not implicitly call syncBodies");
        s.physics->syncBodies(s);
        auto hitNew = s.physics->raycast(s, Ray{{0, 0, 0}, {0, 0, -1}}, 20.0);
        check(hitNew && hitNew->distance > 10.0,
              "Explicit syncBodies updates Jolt world for subsequent raycast");

        // Tiny overlapBox halfExtents must not assert
        auto tinyOv = s.physics->overlapBox(s, {0, 0, -12}, {0.001f, 0.0f, 0.005f});
        check(!tinyOv.empty(), "overlapBox clamps tiny/zero halfExtents safely");

        // Sleeping body stays grounded == true
        PhysTestScene sSleep;
        Entity floor = sSleep.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{20.f, 0.5f, 20.f});
        Entity sleeper = sSleep.spawn("Sleeper", {0, 0.5f, 0});
        sleeper.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        sleeper.emplace<RigidBodyComponent>();
        GameInput gi{};
        for (int i = 0; i < 300; ++i)
            sSleep.tick(1.0 / 60.0, gi);
        check(sleeper.get<RigidBodyComponent>().grounded,
              "Sleeping body resting on floor retains grounded == true");

        // Multi-subshape deduplication: sliding across terrain cells emits Enter once, Exit zero times
        struct SlideProbe final : Behavior {
            int *en;
            int *ex;
            SlideProbe(int *a, int *b) : en(a), ex(b) {}
            void onCollisionEnter(Entity *) override { ++(*en); }
            void onCollisionExit(Entity *) override { ++(*ex); }
        };
        PhysTestScene sSlide;
        Entity terr = sSlide.spawn("SlideTerrain", {0, 0, 0});
        TerrainComponent stc;
        stc.asset = TerrainAsset::createFlat(64, 1.0f);
        terr.emplace<TerrainComponent>(stc);

        int slideEnter = 0, slideExit = 0;
        Entity slider = sSlide.spawn("Slider", {-10.0f, 0.5f, 0.0f});
        slider.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        auto &slRb = slider.emplace<RigidBodyComponent>();
        slRb.friction = 0.0;
        slRb.velocity = {6.0f, 0.0f, 0.0f};
        slider.attach<SlideProbe>(&slideEnter, &slideExit);
        for (int i = 0; i < 90; ++i)
            sSlide.tick(1.0 / 60.0, gi);
        check(slider.transform().position.x > -3.0f && slideEnter == 1 && slideExit == 0,
              "Multi-subshape deduplication prevents spurious Enter/Exit across terrain edges");
    }

    // 10. Explicit JoltWorld impulse/force/velocity/kinematic APIs, property sync, character slope/layer, and TerrainAsset::loadBinary sanitization
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0, -0.5f, 0});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{30.f, 0.5f, 30.f});

        Entity ball = s.spawn("ApiBall", {0, 3.0f, 0});
        ball.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, Vec3{}, 0.4});
        auto &rb = ball.emplace<RigidBodyComponent>();
        rb.gravity = 0.0;
        rb.mass = 2.0f;
        s.physics->syncBodies(s);

        s.physics->addImpulse(ball.id(), {10.0f, 0.0f, 0.0f}); // mass 2 -> vx = 5.0
        GameInput gi{};
        for (int i = 0; i < 15; ++i)
            s.tick(1.0 / 60.0, gi);
        check(ball.transform().position.x > 1.0f, "JoltWorld::addImpulse accelerates dynamic body");

        s.physics->setLinearVelocity(ball.id(), {0.0f, 0.0f, -6.0f});
        s.tick(1.0 / 60.0, gi);
        check(ball.get<RigidBodyComponent>().velocity.z < -5.5f,
              "JoltWorld::setLinearVelocity updates body velocity");

        // Property sync: change mass, gravity, damping at runtime
        ball.get<RigidBodyComponent>().mass = 4.0f;
        ball.get<RigidBodyComponent>().gravity = 1.0;
        ball.get<RigidBodyComponent>().linearDamping = 0.0f;
        for (int i = 0; i < 20; ++i) {
            s.physics->addForce(ball.id(), {0.0f, 100.0f, 0.0f}); // > weight (~72N) -> rises
            s.tick(1.0 / 60.0, gi);
        }
        check(ball.transform().position.y > 3.2f,
              "JoltWorld::addForce & runtime mass/gravity/damping sync work cleanly");

        // moveKinematic explicit API
        Entity kBox = s.spawn("KinApi", {10.0f, 0.5f, 0.0f});
        kBox.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        auto &krb = kBox.emplace<RigidBodyComponent>();
        krb.motion = MotionType::Kinematic;
        s.physics->syncBodies(s);
        s.physics->moveKinematic(kBox.id(), {11.0f, 0.5f, 0.0f}, Quat{1, 0, 0, 0}, 1.0 / 60.0);
        s.tick(1.0 / 60.0, gi);
        auto kHit = s.physics->raycast(s, Ray{{11.0f, 3.0f, 0.0f}, {0, -1, 0}}, 6.0);
        check(kHit && kHit->entity == kBox.id() && std::abs(kBox.transform().position.x - 11.0f) < 0.05f,
              "JoltWorld::moveKinematic moves kinematic body");

        // CharacterVirtual layer filtering & maxSlopeAngleDeg update
        Entity ch = s.spawn("LayerChar", {0.0f, 0.1f, 5.0f});
        auto &chc = ch.emplace<CharacterControllerComponent>();
        chc.layer = PhysicsLayer::Enemy;
        chc.maxSlopeAngleDeg = 60.0f;
        s.tick(1.0 / 60.0, gi);
        check(!s.physics->raycast(s, Ray{{-3.0f, 0.9f, 5.0f}, {1, 0, 0}}, 10.0, PhysicsLayer::Player),
              "CharacterControllerComponent::layer filters out mismatched raycast mask");
        auto chHit =
            s.physics->raycast(s, Ray{{-3.0f, 0.9f, 5.0f}, {1, 0, 0}}, 10.0, PhysicsLayer::Enemy);
        check(chHit && chHit->entity == ch.id(),
              "CharacterControllerComponent::layer matches PhysicsLayer::Enemy raycast");

        // TerrainAsset::loadBinary sanitizes NaN / -Inf / legacy FLT_MAX hole sentinel
        auto tmpTerr = std::filesystem::temp_directory_path() / "sos_b11_sanitize_test.sosterrain";
        {
            TerrainAsset src;
            src.reset(8, 8, 1.0f);
            src.setHeightAt(2, 2, 4.5f);
            check(src.saveBinary(tmpTerr.string()), "TerrainAsset::saveBinary writes v2 file");

            // Patch vertex (1,1) to NaN, (3,3) to -Inf, (4,4) to legacy kNoCollisionHeight
            std::fstream f(tmpTerr, std::ios::binary | std::ios::in | std::ios::out);
            const std::streamoff headerBytes = 4 + 4 + 4 + 4 + 4;
            auto writeFloatAt = [&](int vx, int vz, float val) {
                f.seekp(headerBytes + std::streamoff((vz * 8 + vx) * sizeof(float)));
                f.write(reinterpret_cast<const char *>(&val), sizeof(float));
            };
            writeFloatAt(1, 1, std::numeric_limits<float>::quiet_NaN());
            writeFloatAt(3, 3, -std::numeric_limits<float>::infinity());
            writeFloatAt(4, 4, TerrainAsset::kNoCollisionHeight);
        }
        TerrainAsset loaded;
        check(loaded.loadBinary(tmpTerr.string()), "TerrainAsset::loadBinary reads patched file");
        std::error_code ec;
        std::filesystem::remove(tmpTerr, ec);
        check(std::isfinite(loaded.heights[1u * 8u + 1u]) &&
                  std::isfinite(loaded.heights[3u * 8u + 3u]) &&
                  std::isfinite(loaded.heights[4u * 8u + 4u]) &&
                  loaded.isCellHole(4, 4) && std::abs(loaded.heightAt(2, 2) - 4.5f) < 1e-5f,
              "B11: TerrainAsset::loadBinary sanitizes NaN/-Inf and converts legacy FLT_MAX holes");
    }

    std::cout << "PASS SosPhysicsTests (Jolt v5.7, 1:1 TerrainAsset, FLT_MAX holes, SetHeights, "
                 "Triggers/Contacts, CharacterVirtual)\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL SosPhysicsTests: " << e.what() << "\n";
    return 1;
}
