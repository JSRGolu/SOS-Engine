#include "ai/GameplayAi.hpp"
#include "ai/NavAgentComponent.hpp"
#include "ai/NavMesh.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "physics/JoltWorld.hpp"
#include "render/DebugDraw.hpp"
#include "scene/Behavior.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sos;

namespace {
struct PhysTestScene final : Scene {
    void build() override {}
};

void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

void runNavMeshWaveB1Tests();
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

    runNavMeshWaveB1Tests();

    std::cout << "PASS SosPhysicsTests (Jolt v5.7, 1:1 TerrainAsset, FLT_MAX holes, SetHeights, "
                 "Triggers/Contacts, CharacterVirtual, NavMeshWaveB1)\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL SosPhysicsTests: " << e.what() << "\n";
    return 1;
}

namespace {

bool writeMinimalFloorGlb(const std::filesystem::path &outPath, float halfSize = 6.0f) {
    // 4 vertices * 3 floats = 48 bytes; 6 uint16 indices = 12 bytes -> total BIN = 60 bytes (4-byte aligned)
    const float positions[12] = {
        -halfSize, 0.0f, -halfSize, // 0
        -halfSize, 0.0f, halfSize,  // 1
        halfSize,  0.0f, halfSize,  // 2
        halfSize,  0.0f, -halfSize  // 3
    };
    const std::uint16_t indices[6] = {0, 1, 2, 0, 2, 3};

    std::vector<std::uint8_t> bin(60, 0);
    std::memcpy(bin.data(), positions, sizeof(positions));
    std::memcpy(bin.data() + 48, indices, sizeof(indices));

    std::string json =
        "{\"asset\":{\"version\":\"2.0\"},"
        "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"mesh\":0,\"translation\":[100.0,0.0,0.0]}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
        "\"buffers\":[{\"byteLength\":60}],"
        "\"bufferViews\":["
        "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},"
        "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":12}"
        "],"
        "\"accessors\":["
        "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\","
        "\"min\":[-6.0,0.0,-6.0],\"max\":[6.0,0.0,6.0]},"
        "{\"bufferView\":1,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}"
        "]}";
    while (json.size() % 4 != 0)
        json.push_back(' ');

    const std::uint32_t jsonLen = std::uint32_t(json.size());
    const std::uint32_t binLen = std::uint32_t(bin.size());
    const std::uint32_t totalLen = 12u + 8u + jsonLen + 8u + binLen;

    std::ofstream os(outPath, std::ios::binary | std::ios::trunc);
    if (!os.is_open())
        return false;

    auto writeU32 = [&](std::uint32_t v) {
        os.write(reinterpret_cast<const char *>(&v), sizeof(v));
    };
    writeU32(0x46546C67u); // "glTF"
    writeU32(2u);
    writeU32(totalLen);

    writeU32(jsonLen);
    writeU32(0x4E4F534Au); // "JSON"
    os.write(json.data(), std::streamsize(json.size()));

    writeU32(binLen);
    writeU32(0x004E4942u); // "BIN\0"
    os.write(reinterpret_cast<const char *>(bin.data()), std::streamsize(bin.size()));
    return os.good();
}

void runNavMeshWaveB1Tests() {
    // A. Baking ColliderComponent (Box/Sphere), TerrainComponent (rotated/translated + hole),
    //    InstancedMeshComponent, visible == false exclusion, and GltfModelComponent (.glb)
    {
        PhysTestScene s;

        // 1. Box collider floor (no MeshComponent) + Sphere collider obstacle
        Entity colFloor = s.spawn("ColliderFloor", {0.0f, -0.5f, 0.0f});
        {
            ColliderComponent c;
            c.shape = Shape::Box;
            c.half = {10.0f, 0.5f, 10.0f};
            colFloor.emplace<ColliderComponent>(c);
        }
        Entity sphereObs = s.spawn("SphereObstacle", {0.0f, 0.5f, 0.0f});
        {
            ColliderComponent c;
            c.shape = Shape::Sphere;
            c.radius = 1.5;
            sphereObs.emplace<ColliderComponent>(c);
        }

        // 2. Rotated + translated TerrainComponent at (40, 2, 0), rotated 45 deg around Y
        //    Size: 16x16 with cellSize=1.0 -> local spans [-7.5..+7.5] in X and Z.
        //    Rotated 45 deg around Y, local corner (7, 0, 7) maps to world (40 + 7*sqrt(2), 2, 0) ~ (49.9, 2, 0)
        //    whereas without rotation it would only reach X = 47.5!
        Entity terrEnt = s.spawn("RotatedTerrain", {40.0f, 2.0f, 0.0f});
        terrEnt.transform().rotation = {0.0f, float(pi * 0.25), 0.0f};
        {
            TerrainComponent tc;
            tc.asset = TerrainAsset::createFlat(16, 1.0f);
            tc.asset->setCellHole(7, 7, true);
            terrEnt.emplace<TerrainComponent>(tc);
        }

        // 3. InstancedMeshComponent floor tiles at (0, 0, 80) and (4, 0, 80)
        Entity instEnt = s.spawn("InstancedFloor", {0.0f, -0.5f, 80.0f});
        {
            InstancedMeshComponent im;
            im.asset = PrimitiveFactory::createCube();
            im.visible = true;
            im.add({0.0f, 0.0f, 0.0f}, {6.0f, 1.0f, 6.0f});
            im.add({5.0f, 0.0f, 0.0f}, {6.0f, 1.0f, 6.0f});
            instEnt.emplace<InstancedMeshComponent>(std::move(im));
        }

        // 4. Hidden MeshComponent & hidden InstancedMeshComponent must be excluded
        Entity hiddenMesh = s.spawn("HiddenFloor", {0.0f, -0.5f, 120.0f});
        hiddenMesh.transform().scale = {10.0f, 1.0f, 10.0f};
        {
            MeshComponent mc;
            mc.asset = PrimitiveFactory::createCube();
            mc.visible = false;
            hiddenMesh.emplace<MeshComponent>(std::move(mc));
        }
        Entity hiddenInst = s.spawn("HiddenInstFloor", {0.0f, -0.5f, 140.0f});
        {
            InstancedMeshComponent im;
            im.asset = PrimitiveFactory::createCube();
            im.visible = false;
            im.add({0.0f, 0.0f, 0.0f}, {10.0f, 1.0f, 10.0f});
            hiddenInst.emplace<InstancedMeshComponent>(std::move(im));
        }

        // 5. GltfModelComponent pointing to minimal .glb (node translated by +100 X, entity at +50 X -> world +150 X)
        const auto tmpGlb =
            std::filesystem::temp_directory_path() / "sos_nav_wave_b1_floor.glb";
        check(writeMinimalFloorGlb(tmpGlb, 6.0f), "Synthesize minimal .glb floor");
        Entity gltfEnt = s.spawn("GltfFloor", {50.0f, 0.0f, 0.0f});
        {
            GltfModelComponent gm;
            gm.path = tmpGlb.string();
            gltfEnt.emplace<GltfModelComponent>(std::move(gm));
        }

        auto nav = NavMesh::bakeFromScene(s);
        std::error_code ec;
        std::filesystem::remove(tmpGlb, ec);

        check(nav && nav->valid(), "WaveB1: NavMesh bakes from Collider + Terrain + Instanced + glTF");

        auto pCollider = nav->findPath({-5.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f});
        check(pCollider.size() >= 3,
              "WaveB1: Collider Box floor + Sphere obstacle routes around obstacle");

        auto pTerrain = nav->findPath({32.0f, 2.0f, 0.0f}, {48.5f, 2.0f, 0.0f});
        check(!pTerrain.empty(),
              "WaveB1: Rotated TerrainComponent WorldTransform reaches rotated corner at X=48.5");

        auto pInst = nav->findPath({-1.0f, 0.0f, 80.0f}, {6.0f, 0.0f, 80.0f});
        check(!pInst.empty(), "WaveB1: InstancedMeshComponent islands bake and connect cleanly");

        auto pHiddenM = nav->findPath({-2.0f, 0.0f, 120.0f}, {2.0f, 0.0f, 120.0f});
        auto pHiddenI = nav->findPath({-2.0f, 0.0f, 140.0f}, {2.0f, 0.0f, 140.0f});
        check(pHiddenM.empty() && pHiddenI.empty(),
              "WaveB1: visible == false MeshComponent & InstancedMeshComponent are excluded");

        auto pGltf = nav->findPath({146.0f, 0.0f, -2.0f}, {154.0f, 0.0f, 2.0f});
        check(!pGltf.empty(),
              "WaveB1: GltfModelComponent bakes node hierarchy transformed by entity WorldTransform");
    }

    // B. Invalid NavMeshSettings safety
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0.0f, -0.5f, 0.0f});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{10.0f, 0.5f, 10.0f});

        NavMeshSettings badCell{};
        badCell.cellSize = 0.0f;
        check(!NavMesh::bakeFromScene(s, badCell), "WaveB1: cellSize == 0 fails safely without crash");

        NavMeshSettings badNeg{};
        badNeg.cellSize = -0.5f;
        check(!NavMesh::bakeFromScene(s, badNeg), "WaveB1: cellSize < 0 fails safely");

        NavMeshSettings badRadius{};
        badRadius.agentRadius = 0.0f;
        check(!NavMesh::bakeFromScene(s, badRadius), "WaveB1: agentRadius <= 0 fails safely");

        // Extreme grid size > 16M cells
        Entity giant = s.spawn("Giant", {0.0f, -0.5f, 0.0f});
        giant.emplace<ColliderComponent>(Shape::Box, Vec3{5000.0f, 0.5f, 5000.0f});
        NavMeshSettings tinyCell{};
        tinyCell.cellSize = 0.2f;
        check(!NavMesh::bakeFromScene(s, tinyCell),
              "WaveB1: extreme >16M cell grid fails safely without OOM");
    }

    // C. 200+ agent spawn/destroy churn test (no 128-agent dtCrowd leak) + rebake generation re-bind + stop()
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0.0f, -0.5f, 0.0f});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{20.0f, 0.5f, 20.0f});
        s.navMesh = NavMesh::bakeFromScene(s);
        check(s.navMesh && s.navMesh->valid(), "WaveB1: churn test floor baked");

        for (int wave = 0; wave < 12; ++wave) {
            std::vector<std::uint64_t> ids;
            ids.reserve(20);
            for (int k = 0; k < 20; ++k) {
                Entity ag = s.spawn("ChurnAgent", {-6.0f + float(k % 5), 0.0f, -4.0f + float(k / 5)});
                auto &na = ag.emplace<NavAgentComponent>();
                na.setDestination({6.0f, 0.0f, 4.0f});
                ids.push_back(ag.uuid());
            }
            s.tick(1.0 / 60.0, {});
            for (std::uint64_t id : ids) {
                Entity ag = s.find(id);
                check(ag.valid() && ag.get<NavAgentComponent>().crowdAgentIdx >= 0,
                      "WaveB1: churn batch agent registered cleanly in dtCrowd");
                ag.destroy();
            }
            s.tick(1.0 / 60.0, {});
        }

        // After 240 spawned & destroyed agents, 100 simultaneous agents must all register cleanly
        std::vector<std::uint64_t> finalIds;
        for (int k = 0; k < 100; ++k) {
            Entity ag = s.spawn("FinalAgent", {-8.0f + float(k % 10) * 1.5f, 0.0f,
                                               -8.0f + float(k / 10) * 1.5f});
            auto &na = ag.emplace<NavAgentComponent>();
            na.setDestination({0.0f, 0.0f, 0.0f});
            finalIds.push_back(ag.uuid());
        }
        s.tick(1.0 / 60.0, {});
        for (std::uint64_t id : finalIds) {
            Entity ag = s.find(id);
            check(ag.valid() && ag.get<NavAgentComponent>().crowdAgentIdx >= 0,
                  "WaveB1: 100 post-churn agents register (zero 128-agent dtCrowd leak)");
            ag.destroy();
        }
        s.tick(1.0 / 60.0, {});

        // Rebake generation test & stop() test
        Entity runner = s.spawn("Runner", {-6.0f, 0.0f, 0.0f});
        auto &rna = runner.emplace<NavAgentComponent>();
        rna.maxSpeed = 5.0f;
        rna.setDestination({8.0f, 0.0f, 0.0f});
        s.tick(1.0 / 60.0, {});
        const std::uint64_t oldId = s.navMesh->id();
        check(rna.boundNavMeshId == oldId && rna.crowdAgentIdx >= 0,
              "WaveB1: agent binds to initial NavMesh ID");

        s.navMesh = NavMesh::bakeFromScene(s);
        check(s.navMesh && s.navMesh->id() != oldId, "WaveB1: rebake generates new NavMesh ID");
        for (int i = 0; i < 60; ++i)
            s.tick(1.0 / 60.0, {});
        check(rna.boundNavMeshId == s.navMesh->id(),
              "WaveB1: stale crowdAgentIdx re-binds cleanly to new NavMesh ID after rebake");
        check(runner.transform().position.x > -4.0f,
              "WaveB1: agent continues steering toward goal after rebake");

        rna.stop();
        for (int i = 0; i < 40; ++i)
            s.tick(1.0 / 60.0, {});
        const Vec3 settledPos = runner.transform().position;
        for (int i = 0; i < 30; ++i)
            s.tick(1.0 / 60.0, {});
        check(!rna.hasTarget && !rna.hasRequestedTarget &&
                  length(runner.transform().position - settledPos) < 1e-4f &&
                  runner.transform().position.x < 6.0f,
              "WaveB1: stop() invokes resetMoveTarget and halts agent movement");
    }

    // D. NavAgentComponent + CharacterControllerComponent bridge
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0.0f, -0.5f, 0.0f});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{20.0f, 0.5f, 20.0f});
        s.navMesh = NavMesh::bakeFromScene(s);
        check(s.navMesh && s.navMesh->valid(), "WaveB1: CharBridge floor baked");

        Entity npc = s.spawn("CharNpc", {-5.0f, 0.1f, 0.0f});
        auto &cc = npc.emplace<CharacterControllerComponent>();
        cc.walkSpeed = 5.0f;
        auto &na = npc.emplace<NavAgentComponent>();
        na.maxSpeed = 4.5f;
        na.stoppingDistance = 0.4f;
        na.setDestination({5.0f, 0.0f, 0.0f});

        // One crowd update alone must set cc.wishVelocity WITHOUT overwriting transform directly
        const Vec3 posBefore = npc.transform().position;
        s.navMesh->updateCrowd(1.0 / 60.0, s);
        check(cc.wishVelocity.x > 0.05f && length(npc.transform().position - posBefore) < 1e-5f,
              "WaveB1: NavAgent+CharacterController sets wishVelocity without overwriting transform");

        for (int i = 0; i < 180; ++i)
            s.tick(1.0 / 60.0, {});
        check(cc.grounded && na.arrived && npc.transform().position.x > 4.4f &&
                  length(cc.wishVelocity) < 1e-3f,
              "WaveB1: CharacterController walks to destination via crowd wishVelocity and auto-brakes");
    }

    // E. .sosnav binary save/load round-trip & corrupt/truncated rejection
    {
        PhysTestScene s;
        Entity floor = s.spawn("Floor", {0.0f, -0.5f, 0.0f});
        floor.emplace<ColliderComponent>(Shape::Box, Vec3{15.0f, 0.5f, 15.0f});
        auto baked = NavMesh::bakeFromScene(s);
        check(baked && baked->valid(), "WaveB1: .sosnav source bake valid");

        const auto tmpNav = std::filesystem::temp_directory_path() / "sos_wave_b1_test.sosnav";
        check(baked->saveBinary(tmpNav), "WaveB1: saveBinary succeeds");

        auto loaded = NavMesh::loadBinary(tmpNav);
        check(loaded && loaded->valid(), "WaveB1: loadBinary restores valid NavMesh");
        auto path = loaded->findPath({-5.0f, 0.0f, -5.0f}, {5.0f, 0.0f, 5.0f});
        check(!path.empty(), "WaveB1: loaded NavMesh computes valid path");

        // Loaded NavMesh drives dtCrowd cleanly
        s.navMesh = loaded;
        Entity bot = s.spawn("LoadedBot", {-4.0f, 0.0f, 0.0f});
        auto &bna = bot.emplace<NavAgentComponent>();
        bna.maxSpeed = 5.0f;
        bna.setDestination({4.0f, 0.0f, 0.0f});
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, {});
        check(bot.transform().position.x > -1.0f,
              "WaveB1: loaded .sosnav NavMesh drives dtCrowd steering");

        // Corrupt & truncated rejection
        {
            const auto badPath =
                std::filesystem::temp_directory_path() / "sos_wave_b1_corrupt.sosnav";
            {
                std::ofstream bad(badPath, std::ios::binary | std::ios::trunc);
                bad << "BADMAGIC123456";
            }
            check(!NavMesh::loadBinary(badPath), "WaveB1: loadBinary rejects bad magic");

            // Truncate valid file to 24 bytes
            std::error_code ec;
            std::filesystem::copy_file(tmpNav, badPath,
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::resize_file(badPath, 24, ec);
            check(!NavMesh::loadBinary(badPath), "WaveB1: loadBinary rejects truncated file");

            std::filesystem::remove(badPath, ec);
        }
        std::error_code ec;
        std::filesystem::remove(tmpNav, ec);
    }

    // F. GameplayAi.hpp unit tests: FiniteStateMachine, WaypointPatrol, AiPerception
    {
        enum class GuardState { Idle, Patrol, Chase };
        int enterCount = 0, exitCount = 0;
        double updateSum = 0.0;

        ai::FiniteStateMachine<GuardState> fsm(GuardState::Idle);
        fsm.bind(
            GuardState::Idle, [&]() { ++enterCount; },
            [&](double dt) { updateSum += dt; }, [&]() { ++exitCount; });
        fsm.bind(
            GuardState::Chase, [&]() { ++enterCount; },
            [&](double dt) { updateSum += dt * 2.0; }, [&]() { ++exitCount; });

        fsm.start();
        check(fsm.currentState() == GuardState::Idle && enterCount == 1,
              "WaveB1: FSM start triggers onEnter");
        fsm.update(0.25);
        check(std::abs(fsm.timeInState() - 0.25) < 1e-6 && std::abs(updateSum - 0.25) < 1e-6,
              "WaveB1: FSM update tracks timeInState and onUpdate");
        check(fsm.transitionTo(GuardState::Chase), "WaveB1: FSM transition returns true");
        check(fsm.currentState() == GuardState::Chase && fsm.previousState() == GuardState::Idle &&
                  exitCount == 1 && enterCount == 2 && fsm.timeInState() == 0.0,
              "WaveB1: FSM transition invokes onExit/onEnter and resets timer");
        fsm.update(0.5);
        check(std::abs(fsm.timeInState() - 0.5) < 1e-6 && std::abs(updateSum - 1.25) < 1e-6,
              "WaveB1: FSM new state onUpdate runs cleanly");

        // WaypointPatrol Loop & PingPong
        ai::WaypointPatrol patrol;
        patrol.waypoints = {{0.f, 0.f, 0.f}, {5.f, 0.f, 0.f}, {10.f, 0.f, 0.f}};
        patrol.mode = ai::PatrolMode::PingPong;
        patrol.waitTimeSec = 0.2f;

        NavAgentComponent pag;
        patrol.update(0.016, pag);
        check(pag.hasTarget && length(pag.target - Vec3{0.f, 0.f, 0.f}) < 1e-4f,
              "WaveB1: WaypointPatrol sets first waypoint");
        pag.arrived = true;
        patrol.update(0.1f, pag); // enter wait
        patrol.update(0.15f, pag); // still waiting
        check(patrol.waiting && patrol.currentIndex == 0,
              "WaveB1: WaypointPatrol honors waitTimeSec");
        patrol.update(0.1f, pag); // wait finishes -> index 1
        check(!patrol.waiting && patrol.currentIndex == 1 &&
                  length(pag.target - Vec3{5.f, 0.f, 0.f}) < 1e-4f,
              "WaveB1: WaypointPatrol advances after wait");
        pag.arrived = true;
        patrol.update(0.016, pag);
        patrol.update(0.25f, pag); // -> index 2
        check(patrol.currentIndex == 2, "WaveB1: WaypointPatrol reaches end waypoint");
        pag.arrived = true;
        patrol.update(0.016, pag);
        patrol.update(0.25f, pag); // ping-pong back to index 1
        check(patrol.currentIndex == 1, "WaveB1: WaypointPatrol PingPong reverses at end");

        // AiPerception
        PhysTestScene sPerc;
        Entity watcher = sPerc.spawn("Watcher", {0.0f, 1.0f, 0.0f});
        Entity target = sPerc.spawn("Target", {0.0f, 1.0f, -10.0f});
        target.emplace<ColliderComponent>(Shape::Box, Vec3{0.5f, 0.5f, 0.5f});
        Entity wall = sPerc.spawn("Wall", {0.0f, 1.0f, -5.0f});
        auto &wc = wall.emplace<ColliderComponent>(Shape::Box, Vec3{4.0f, 2.0f, 0.5f});
        wc.layer = PhysicsLayer::World;
        sPerc.physics->syncBodies(sPerc);

        check(!ai::AiPerception::hasLineOfSight(sPerc, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, -10.0f},
                                                watcher.uuid(), target.uuid(), 30.0f, 0.0f,
                                                {0.0f, 0.0f, -1.0f}),
              "WaveB1: AiPerception::hasLineOfSight detects blocking wall");
        wall.get<TagComponent>().active = false;
        sPerc.physics->syncBodies(sPerc);
        check(ai::AiPerception::hasLineOfSight(sPerc, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, -10.0f},
                                               watcher.uuid(), target.uuid(), 30.0f, 0.5f,
                                               {0.0f, 0.0f, -1.0f}),
              "WaveB1: AiPerception::hasLineOfSight succeeds when unobstructed & within FOV");
        check(!ai::AiPerception::hasLineOfSight(sPerc, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, -10.0f},
                                                watcher.uuid(), target.uuid(), 30.0f, 0.5f,
                                                {0.0f, 0.0f, 1.0f}),
              "WaveB1: AiPerception::hasLineOfSight rejects target outside FOV");
        check(!ai::AiPerception::hasLineOfSight(sPerc, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, -10.0f},
                                                watcher.uuid(), target.uuid(), 5.0f),
              "WaveB1: AiPerception::hasLineOfSight rejects target beyond maxRange");
        check(ai::AiPerception::canHear({0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 4.0f}, 5.0f) &&
                  !ai::AiPerception::canHear({0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 4.1f}, 5.0f),
              "WaveB1: AiPerception::canHear checks radius accurately");

        sPerc.physics.reset();
        check(ai::AiPerception::hasLineOfSight(sPerc, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, -10.0f}),
              "WaveB1: AiPerception::hasLineOfSight falls back cleanly when physics is null");
    }

    // 9. Wave B2 Cross-Subsystem: Jolt ContactInfo payload & GltfModelComponent Shape::Mesh collider
    {
        struct ContactRecorder : Behavior {
            int enterCount = 0;
            Vec3 lastPoint{};
            Vec3 lastNormal{};
            float lastImpulse = 0.f;
            using Behavior::onCollisionEnter;
            void onCollisionEnter(Entity *, const ContactInfo &info) override {
                ++enterCount;
                lastPoint = info.point;
                lastNormal = info.normal;
                lastImpulse = info.impulse;
            }
        };

        const std::filesystem::path gltfFloor =
            std::filesystem::temp_directory_path() / "sos_wave_b2_jolt_floor.glb";
        check(writeMinimalFloorGlb(gltfFloor, 8.0f), "WaveB2: synthesize .glb floor for Jolt Mesh");

        PhysTestScene s;
        Entity floor = s.spawn("GltfFloor", {0.f, 0.f, 0.f});
        auto &gm = floor.emplace<GltfModelComponent>();
        gm.path = gltfFloor.string();
        auto &fc = floor.emplace<ColliderComponent>();
        fc.shape = Shape::Mesh;

        Entity ball = s.spawn("DropBall", {100.f, 2.5f, 0.f}); // GLB floor node is translated +100 X
        ball.emplace<ColliderComponent>(Shape::Sphere, Vec3{0.5f, 0.5f, 0.5f});
        ball.get<ColliderComponent>().radius = 0.5;
        auto &rb = ball.emplace<RigidBodyComponent>();
        rb.mass = 2.0f;
        rb.inverseMass = 0.5;
        rb.velocity = {0.f, -5.f, 0.f};
        auto &rec = ball.attach<ContactRecorder>();

        GameInput gi{};
        for (int i = 0; i < 90; ++i)
            s.tick(1.0 / 60.0, gi);

        std::error_code ec;
        std::filesystem::remove(gltfFloor, ec);

        check(rec.enterCount >= 1, "WaveB2: dynamic body collides with GltfModelComponent Shape::Mesh");
        check(rec.lastNormal.y > 0.7f, "WaveB2: ContactInfo reports upward floor normal");
        check(rec.lastImpulse > 1.0f, "WaveB2: ContactInfo reports positive impact impulse");
        check(std::abs(rec.lastPoint.x - 100.f) < 1.5f && std::abs(rec.lastPoint.y) < 1.0f,
              "WaveB2: ContactInfo reports world contact point near glTF floor surface");
        check(ball.transform().position.y > 0.2f && ball.transform().position.y < 1.2f,
              "WaveB2: ball rests on GltfModelComponent Mesh collider instead of falling through");
    }
}

} // namespace
