#include "physics/JoltWorld.hpp"
#include "render/DebugDraw.hpp"
#include "scene/Behavior.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <cmath>
#include <iostream>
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

    std::cout << "PASS SosPhysicsTests (Jolt v5.7, 1:1 TerrainAsset, FLT_MAX holes, SetHeights, "
                 "Triggers/Contacts, CharacterVirtual)\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL SosPhysicsTests: " << e.what() << "\n";
    return 1;
}
