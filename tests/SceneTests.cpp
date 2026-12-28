#include "ai/NavAgentComponent.hpp"
#include "ai/NavMesh.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/FontAsset.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include "game/DataDrivenScene.hpp"
#include "game/SettingsCodec.hpp"
#include "game/SettingsMenu.hpp"
#include "game/UiContext.hpp"
#include "game/UiDocument.hpp"
#include "input/InputMap.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "render/DynamicScaler.hpp"
#include "render/Frustum.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/AnimationPlayer.hpp"
#include "scene/Animator.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/SceneManager.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/TimeOfDay.hpp"
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
using namespace sos;
namespace {
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
} // namespace

namespace test_ns {
class SampleNamespacedBehavior : public Behavior {
  public:
    float speed = 1.0f;
    explicit SampleNamespacedBehavior(const BehaviorRegistry::PropertyMap &props) {
        PropertyBag bag{&props};
        speed = bag.getFloat("speed", 1.0f);
    }
};
class SampleDefaultedBehavior : public Behavior {
  public:
    int power = 10;
    explicit SampleDefaultedBehavior(const BehaviorRegistry::PropertyMap &props) {
        PropertyBag bag{&props};
        power = bag.getInt("power", 10);
    }
};
} // namespace test_ns

SOS_REGISTER_BEHAVIOR("TestNsBehavior", test_ns::SampleNamespacedBehavior);
SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS("TestDefaultedBehavior", test_ns::SampleDefaultedBehavior,
                                    {{"power", "42"}, {"label", "hero"}});

namespace {
struct Blank final : Scene {
    void build() override {}
};
struct Counts {
    int start = 0, update = 0, fixed = 0, trigger = 0, collision = 0, alive = 0;
};
class Probe final : public Behavior {
    Counts &n;

  public:
    explicit Probe(Counts &c) : n(c) { ++n.alive; }
    ~Probe() { --n.alive; }
    void onStart() override { ++n.start; }
    void onUpdate(double) override { ++n.update; }
    void onFixedUpdate(double) override { ++n.fixed; }
    void onTriggerEnter(Entity *) override { ++n.trigger; }
    void onCollisionEnter(Entity *) override { ++n.collision; }
};
class SpawnDuringTick final : public Behavior {
    Counts &counts;
    bool spawned = false;

  public:
    explicit SpawnDuringTick(Counts &c) : counts(c) {}
    void onFixedUpdate(double) override {
        if (spawned)
            return;
        spawned = true;
        auto child = scene().spawn("CHILD");
        child.emplace<ColliderComponent>();
        {
            RigidBodyComponent rb;
            rb.motion = MotionType::Kinematic;
            child.emplace<RigidBodyComponent>(rb);
        }
        child.attach<Probe>(counts);
    }
};
void lifecycle() {
    Counts c;
    SceneManager manager;
    manager.add("LAB", [] { return std::make_unique<Blank>(); });
    manager.load(0);
    auto &s = manager.scene();
    auto sensor = s.spawn("SENSOR");
    sensor.emplace<ColliderComponent>().isTrigger = true;
    auto body = s.spawn("ACTOR");
    body.emplace<ColliderComponent>();
    {
        RigidBodyComponent rb;
        rb.motion = MotionType::Kinematic;
        body.emplace<RigidBodyComponent>(rb);
    }
    body.attach<Probe>(c);
    auto wall = s.spawn("WALL");
    wall.emplace<ColliderComponent>();
    for (int i = 0; i < 8; ++i)
        s.tick(1. / 60, {});
    check(c.start == 1 && c.fixed == 8 && c.update == 8 && c.collision == 1 && c.trigger == 1,
          "Lifecycle counts");
    body.transform().position.x = 5;
    s.tick(1. / 60, {});
    body.transform().position.x = 0;
    s.tick(1. / 60, {});
    check(c.trigger == 2 && c.collision == 2, "Contact re-entry");
    auto id = body.uuid();
    body.destroy();
    s.tick(1. / 60, {});
    check(!s.find(id) && c.alive == 0, "Deferred destruction");
    s.spawn("OWNER").attach<Probe>(c);
    manager.reset();
    check(!c.alive && manager.scene().entities().empty(), "Reset ownership");
    Counts nested;
    auto &next = manager.scene();
    next.spawn("VOLUME").emplace<ColliderComponent>().isTrigger = true;
    next.spawn("SPAWNER").attach<SpawnDuringTick>(nested);
    next.tick(1. / 60, {});
    next.tick(1. / 60, {});
    check(nested.start == 1 && nested.trigger == 1, "First contact of a newly spawned script");
    manager.reset();
}
void rayTests() {
    Blank s;
    for (auto shape : {Shape::Sphere, Shape::Box, Shape::Capsule}) {
        auto target = s.spawn("TARGET", {0, 0, -4});
        target.emplace<ColliderComponent>(ColliderComponent{shape, {1, 1, 1}, 1, 1});
        auto hit = s.physics->raycast(s, {{}, {0, 0, -4}}, 6);
        check(hit && hit->entity == target.uuid() && std::abs(hit->distance - 3) < 1e-4 &&
                  hit->normal.z > .99f,
              "Ray surface");
        check(!s.physics->raycast(s, {{}, {0, 0, -1}}, 2), "Ray range");
        check(!s.physics->raycast(s, {{}, {0, 0, -1}}, 10, PhysicsLayer::All, target.id()),
              "Ray ignored entity");
        target.get<ColliderComponent>().isTrigger = true;
        s.physics->syncBodies(s);
        check(!s.physics->raycast(s, {{}, {0, 0, -1}}, 8), "Trigger mask");
        if (shape == Shape::Capsule) {
            target.get<ColliderComponent>().isTrigger = false;
            s.physics->syncBodies(s);
            hit = s.physics->raycast(s, {{0, 3, -4}, {0, -1, 0}}, 8);
            check(hit && std::abs(hit->distance - 1) < 1e-4 && hit->normal.y > .99f, "Capsule cap");
        }
        target.destroy();
        s.tick(0, {});
    }
    CameraRig rig;
    rig.mode = CameraMode::TopDown;
    rig.follow({}, .1);
    auto ray = rig.screenToWorldRay(400, 300, 800, 600);
    check(length(cross(ray.direction, rig.camera.position * (-1.0f))) < 1e-5f, "Top-down center ray");
    rig.mode = CameraMode::ThirdPerson;
    rig.follow({2, 0, 0}, .1);
    check(dot(rig.camera.forward(), unit(Vec3{2, 0, 0} - rig.camera.position)) > .9999f,
          "Follow target");
    check(PrimitiveFactory::createCube() == PrimitiveFactory::createCube() &&
              !PrimitiveFactory::createSphere()->empty() &&
              !PrimitiveFactory::createPlane()->empty() &&
              !PrimitiveFactory::createCylinder()->empty(),
          "Shared primitives");
    // Shared Projection round-trip across aspects and camera orientations.
    Projection proj;
    Camera cam;
    cam.position = {3.5, 2.2, -1.7};
    cam.yaw = .42;
    cam.pitch = -.18;
    for (double aspect : {1.0, 4.0 / 3.0, 16.0 / 10.0, 16.0 / 9.0, 21.0 / 9.0}) {
        for (Vec3 offset : {Vec3{0, 0, -5}, Vec3{1.4, -.8, -4.2}, Vec3{-2.1, 1.3, -6.0}}) {
            Vec3 target = cam.position + cam.forward() * (-offset.z) + cam.right() * offset.x +
                          cross(cam.right(), cam.forward()) * offset.y;
            auto projected = proj.project(cam, target, aspect);
            check(projected.has_value(), "Point in front projects");
            auto back = proj.ray(cam, projected->x, projected->y, aspect);
            Vec3 delta = target - back.origin;
            float along = dot(delta, back.direction);
            check(along > 0.f && length(delta - back.direction * along) < 1e-5f,
                  "Projection round-trip");
        }
        check(!proj.project(cam, cam.position - cam.forward() * 2.0f, aspect).has_value(),
              "Point behind camera rejected");
    }
    // FrameSize and GraphicsSettings scaling.
    check(FrameSize::make({0, 0}, {0, 0}, 1.f).empty(), "Empty FrameSize");
    auto retina = FrameSize::make({640, 400}, {1280, 800}, .75f);
    check(retina.scene == PixelSize{960, 600} && std::abs(retina.contentScale - 2.0) < 1e-9 &&
              std::abs(retina.aspect - 1.6) < 1e-9,
          "Retina FrameSize");
    auto tiny = FrameSize::make({2, 2}, {2, 2}, .5f);
    check(tiny.scene == PixelSize{1, 1}, "Minimum scene pixel size");
    GraphicsSettings gs;
    check(gs.resolvedScale(1.0) == 1.f && gs.resolvedScale(2.0) == .75f, "Automatic scale");
    gs.renderScale = .82f;
    check(gs.resolvedScale(1.0) == .85f, "Nearest scale snap");
    gs.renderScale = .4f;
    check(gs.resolvedScale(1.0) == .5f, "Lowest scale snap");
    // Picking with FrameSize stays invariant under render scale and content scale.
    auto r1 = rig.screenToWorldRay(320, 200, FrameSize::make({640, 400}, {640, 400}, 1.f));
    auto r2 = rig.screenToWorldRay(320, 200, FrameSize::make({640, 400}, {1280, 800}, .75f));
    check(length(r1.direction - r2.direction) < 1e-6f, "Picking invariant to scale");

    // Milestone B: FixedClock alpha and physics transform interpolation.
    FixedClock clk;
    int ticks = 0;
    clk.advance(FixedClock::step * 1.5, [&](double) { ++ticks; });
    check(ticks == 1 && std::abs(clk.alpha() - .5) < 1e-9, "FixedClock alpha");
    Blank interpScene;
    auto mover = interpScene.spawn("Mover", {0, 10, 0});
    mover.emplace<RigidBodyComponent>(RigidBodyComponent{{6, 0, 0}, 1.f, 0.f}); // Constant +X velocity, zero gravity.
    auto nonPhys = interpScene.spawn("StaticAnim", {0, 0, 0});
    interpScene.tick(FixedClock::step * 1.5, {});
    const auto &mTr = mover.transform();
    check(mTr.hasPrevious && !nonPhys.transform().hasPrevious,
          "Only physics bodies snapshot previous transform");
    auto mid = mTr.interpolated(interpScene.interpolationAlpha());
    check(mid.position.x > mTr.previousPosition.x && mid.position.x < mTr.position.x,
          "Interpolated position between ticks");

    // Milestone C & D: Material presets and spotlight cone cosines.
    auto stone = MaterialAsset::stone();
    auto metal = MaterialAsset::metal();
    auto water = MaterialAsset::water();
    check(stone->texture == ProceduralTexture::Stone && stone->triplanar &&
              metal->metallic > .9f && water->planarReflection,
          "Material presets");
    auto spot = PointLightComponent::spot({1, 1, 1}, 2.f, 10.f, {0, -1, 0}, 20., 35.);
    check(spot.isSpot() && spot.innerConeCos > spot.outerConeCos, "Spotlight cone");

    // Milestone E: DynamicScaler hysteresis and cooldown.
    DynamicScaler scaler;
    scaler.cooldownFrames = 5;
    scaler.reset(1.f);
    for (int i = 0; i < 60; ++i)
        scaler.update(14.0, 10.f);
    check(scaler.currentScale() < 1.f, "DynamicScaler steps down under GPU load");
    float held = scaler.currentScale();
    for (int i = 0; i < 30; ++i)
        scaler.update(9.5, 10.f); // Inside deadband: must stay stable.
    check(scaler.currentScale() == held, "DynamicScaler deadband stability");
    for (int i = 0; i < 120; ++i)
        scaler.update(3.5, 10.f);
    check(scaler.currentScale() == 1.f, "DynamicScaler recovers to 100%");

    // Milestone 1 (v0.3): 6-plane Frustum culling.
    Camera fcam;
    fcam.position = {};
    fcam.yaw = fcam.pitch = 0; // Looks along -Z, right is +X.
    Frustum fr = Frustum::fromCamera(fcam.forward(), fcam.right(), 16. / 9., Projection{});
    check(fr.containsSphere({0, 0, -6}, .5), "Sphere ahead inside frustum");
    check(!fr.containsSphere({0, 0, 6}, .5), "Sphere behind culled");
    check(!fr.containsSphere({30, 0, -6}, .5), "Sphere far right culled");
    check(!fr.containsSphere({0, 30, -6}, .5), "Sphere far top culled");
    check(!fr.containsSphere({0, 0, -2500}, 1.), "Sphere past far plane culled");
    check(fr.containsBox({-1, -1, -8}, {1, 1, -4}), "AABB ahead inside frustum");
    check(!fr.containsBox({-1, -1, 4}, {1, 1, 8}), "AABB behind culled");

    // O(1) Scene::find() + compaction across 2,000 entities.
    Blank bulk;
    std::vector<std::uint64_t> ids;
    ids.reserve(2000);
    for (int i = 0; i < 2000; ++i)
        ids.push_back(bulk.spawn("E" + std::to_string(i), {float(i), 0, 0}).uuid());
    for (size_t i = 0; i < ids.size(); i += 2)
        bulk.find(ids[i]).destroy();
    bulk.tick(0, {});
    check(bulk.entities().size() == 1000, "Compacted 1000 surviving entities");
    for (size_t i = 0; i < ids.size(); ++i)
        check(bulk.find(ids[i]).valid() == ((i % 2) == 1), "O(1) find after compaction");

    // Parent-child hierarchy, dirty-flag caching, cycle rejection, and cascade destroy.
    Blank hier;
    auto root = hier.spawn("Root", {10, 0, 0});
    root.transform().rotation.y = float(pi / 2.0); // +X local maps to -Z world (CCW +Y yaw).
    auto arm = hier.spawn("Arm", {2, 0, 0});
    arm.setParent(root.uuid());
    auto hand = hier.spawn("Hand", {3, 1, 0});
    hand.setParent(arm.uuid());
    auto detached = hier.spawn("Survivor", {0, 0, 0});
    detached.setParent(root.uuid());
    detached.clearParent();

    auto handW1 = hier.worldTransform(hand);
    check(length(handW1.position - Vec3{10, 1, -5}) < 1e-5f, "3-level hierarchy world position");
    auto verBefore = hand.worldVersion();
    auto handW2 = hier.worldTransform(hand);
    check(hand.worldVersion() == verBefore && handW2.position == handW1.position,
          "Static hierarchy does not recompute");
    root.transform().position.y = 4;
    auto handW3 = hier.worldTransform(hand);
    check(hand.worldVersion() > verBefore && std::abs(handW3.position.y - 5.f) < 1e-5f,
          "Parent movement propagates to descendants");

    bool rejectedCycle = false;
    try {
        root.setParent(hand.uuid());
    } catch (const std::invalid_argument &) {
        rejectedCycle = true;
    }
    check(rejectedCycle, "Cyclic parenting rejected");

    // Cascade destroy destroys children, while detached child survives.
    auto armId = arm.uuid(), handId = hand.uuid(), survId = detached.uuid();
    root.destroy();
    check(!hier.find(armId) && !hier.find(handId) && hier.find(survId).valid(),
          "Cascade destroy marks descendants inactive");
    hier.tick(0, {});
    check(hier.entities().size() == 1 && hier.find(survId).valid(),
          "Cascade destroy compacts subtree");

    // Multi-behavior entity + Animator keyframe & procedural sway/spin.
    Counts multiCounts;
    Blank animScene;
    auto bot = animScene.spawn("Bot", {0, 0, 0});
    bot.attach<Probe>(multiCounts);
    auto &anim = bot.attach<Animator>();
    anim.spin({0, 2.0, 0}).bob({0, 1.0, 0}, pi);
    check(bot.behaviorCount() == 2 && bot.getBehavior<Animator>() == &anim,
          "Multiple behaviors attached and queryable");
    for (int i = 0; i < 5; ++i)
        animScene.tick(.1, {});
    check(multiCounts.start == 1 && multiCounts.update == 5 &&
              std::abs(bot.transform().rotation.y - 1.0f) < 1e-5f &&
              std::abs(bot.transform().position.y - 1.0f) < 1e-5f,
          "Animator procedural spin and bob");
    KeyframeTrack track;
    track.ease = Ease::Linear;
    track.mode = Playback::PingPong;
    track.keys = {{0., {0, 0, 0}}, {1., {10, 0, 0}}};
    check(std::abs(track.evaluate(.5).x - 5.) < 1e-9 &&
              std::abs(track.evaluate(1.5).x - 5.) < 1e-9,
          "KeyframeTrack linear ping-pong");
}
void streamedScene() {
    SceneManager manager;
    manager.add("STREAM", [] { return std::make_unique<Blank>(); });
    manager.load(0);
    for (int i = 0; i < 3; ++i) {
        auto &scene = manager.scene();
        scene.enableWorld({}, 1, 1);
        scene.tick(1. / 60, {});
        manager.reset();
        check(manager.scene().terrain.residents().empty(), "Stream cleanup on reset");
    }
}

// Helper: builds a minimal valid 2x2 uncompressed 32-bit TGA (top-left origin) in memory.
std::vector<std::uint8_t> makeTestTga2x2(std::array<std::array<std::uint8_t, 4>, 4> rgba) {
    std::vector<std::uint8_t> out(18 + 16, 0);
    out[2] = 2;    // Uncompressed true-color
    out[12] = 2;   // width = 2
    out[14] = 2;   // height = 2
    out[16] = 32;  // 32 bpp
    out[17] = 0x28; // top-left origin + 8 alpha bits
    for (size_t i = 0; i < 4; ++i) {
        // TGA stores BGRA
        out[18 + i * 4 + 0] = rgba[i][2];
        out[18 + i * 4 + 1] = rgba[i][1];
        out[18 + i * 4 + 2] = rgba[i][0];
        out[18 + i * 4 + 3] = rgba[i][3];
    }
    return out;
}

std::vector<std::uint8_t> buildTestSkinnedGlb() {
    std::vector<std::uint8_t> bin;
    auto appendAligned = [&](const void *src, size_t n) -> std::pair<size_t, size_t> {
        while (bin.size() % 4 != 0)
            bin.push_back(0);
        size_t off = bin.size();
        bin.resize(off + n);
        std::memcpy(bin.data() + off, src, n);
        return {off, n};
    };
    // 2 triangles forming a thin vertical strip from y=0..2: bottom verts (bone 0), top verts (bone 1)
    float pos[] = {
        -.2f, 0.f, 0.f, .2f, 0.f, 0.f, .2f, 2.f, 0.f, -.2f, 2.f, 0.f,
    };
    float nrm[] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    float uv[] = {0, 1, 1, 1, 1, 0, 0, 0}; // glTF V=0 top, V=1 bottom
    std::uint8_t joints[] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0,
    };
    float weights[] = {
        1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0,
    };
    std::uint16_t idx[] = {0, 1, 2, 0, 2, 3};
    // Inverse bind matrices: bone 0 at origin, bone 1 at (0, 1, 0) -> IBM translates by (0, -1, 0)
    float ibms[32] = {
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1,
    };
    // Animation clip 0 ("Idle"): identity rot on node 2 (TipBone)
    // Animation clip 1 ("Bend90"): 90 deg around +Z on node 2 (TipBone)
    float times[] = {0.f, 1.f};
    float rotIdle[] = {0, 0, 0, 1, 0, 0, 0, 1};
    float s45 = std::sin(float(pi) / 4.f), c45 = std::cos(float(pi) / 4.f);
    float rotBend[] = {0, 0, s45, c45, 0, 0, s45, c45};

    // Embedded 2x2 TGA image (green-roughness=128, blue-metallic=204 for MR test too)
    auto tga = makeTestTga2x2({{{{255, 128, 204, 255}}, {{255, 128, 204, 255}},
                                {{255, 128, 204, 255}}, {{255, 128, 204, 255}}}});

    auto bvPos = appendAligned(pos, sizeof(pos));
    auto bvNrm = appendAligned(nrm, sizeof(nrm));
    auto bvUv = appendAligned(uv, sizeof(uv));
    auto bvJnt = appendAligned(joints, sizeof(joints));
    auto bvWgt = appendAligned(weights, sizeof(weights));
    auto bvIdx = appendAligned(idx, sizeof(idx));
    auto bvIbm = appendAligned(ibms, sizeof(ibms));
    auto bvTim = appendAligned(times, sizeof(times));
    auto bvIdl = appendAligned(rotIdle, sizeof(rotIdle));
    auto bvBnd = appendAligned(rotBend, sizeof(rotBend));
    auto bvImg = appendAligned(tga.data(), tga.size());
    while (bin.size() % 4 != 0)
        bin.push_back(0);

    std::string json = "{";
    json += "\"asset\":{\"version\":\"2.0\"},";
    json += "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}],";
    json += "\"bufferViews\":[";
    auto addBv = [&](std::pair<size_t, size_t> p, bool comma = true) {
        json += "{\"buffer\":0,\"byteOffset\":" + std::to_string(p.first) +
                ",\"byteLength\":" + std::to_string(p.second) + "}";
        if (comma)
            json += ",";
    };
    addBv(bvPos);
    addBv(bvNrm);
    addBv(bvUv);
    addBv(bvJnt);
    addBv(bvWgt);
    addBv(bvIdx);
    addBv(bvIbm);
    addBv(bvTim);
    addBv(bvIdl);
    addBv(bvBnd);
    addBv(bvImg, false);
    json += "],\"accessors\":[";
    json += "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},";
    json += "{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},";
    json += "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},";
    json += "{\"bufferView\":3,\"componentType\":5121,\"count\":4,\"type\":\"VEC4\"},";
    json += "{\"bufferView\":4,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"},";
    json += "{\"bufferView\":5,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"},";
    json += "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},";
    json += "{\"bufferView\":7,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},";
    json += "{\"bufferView\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"},";
    json += "{\"bufferView\":9,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}";
    json += "],\"images\":[{\"bufferView\":10,\"mimeType\":\"image/x-tga\"}],";
    json += "\"textures\":[{\"source\":0}],";
    json += "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.9,0.2,0.2,1],"
            "\"baseColorTexture\":{\"index\":0},\"metallicRoughnessTexture\":{\"index\":0},"
            "\"metallicFactor\":1.0,\"roughnessFactor\":1.0},\"emissiveFactor\":[0.5,0.2,0.0],"
            "\"emissiveTexture\":{\"index\":0}}],";
    json += "\"meshes\":[{\"name\":\"SkinnedBar\",\"primitives\":[{\"attributes\":{"
            "\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4},"
            "\"indices\":5,\"material\":0}]}],";
    json += "\"nodes\":[";
    json += "{\"name\":\"BarMesh\",\"mesh\":0,\"skin\":0},";
    json += "{\"name\":\"RootBone\",\"children\":[2]},";
    json += "{\"name\":\"TipBone\",\"translation\":[0,1,0]}";
    json += "],\"skins\":[{\"inverseBindMatrices\":6,\"joints\":[1,2]}],";
    json += "\"animations\":[";
    json += "{\"name\":\"Idle\",\"samplers\":[{\"input\":7,\"output\":8,\"interpolation\":\"LINEAR\"}],"
            "\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}]},";
    json += "{\"name\":\"Bend90\",\"samplers\":[{\"input\":7,\"output\":9,\"interpolation\":\"LINEAR\"}],"
            "\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}]}";
    json += "]}";
    while (json.size() % 4 != 0)
        json.push_back(' ');

    std::uint32_t totalLen = std::uint32_t(12 + 8 + json.size() + 8 + bin.size());
    std::vector<std::uint8_t> glb;
    auto pushU32 = [&](std::uint32_t v) {
        glb.push_back(std::uint8_t(v & 0xFF));
        glb.push_back(std::uint8_t((v >> 8) & 0xFF));
        glb.push_back(std::uint8_t((v >> 16) & 0xFF));
        glb.push_back(std::uint8_t((v >> 24) & 0xFF));
    };
    pushU32(0x46546C67u); // "glTF"
    pushU32(2u);
    pushU32(totalLen);
    pushU32(std::uint32_t(json.size()));
    pushU32(0x4E4F534Au); // "JSON"
    glb.insert(glb.end(), json.begin(), json.end());
    pushU32(std::uint32_t(bin.size()));
    pushU32(0x004E4942u); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

void milestone2AssetsAndAnimation() {
    // 1. Quat & Mat4 round-trip math checks
    Quat qz = quatFromAxisAngle({0, 0, 1}, float(pi / 2.0));
    Vec3 rotX = rotateVec(qz, {1, 0, 0});
    check(std::abs(rotX.x) < 1e-5 && std::abs(rotX.y - 1.f) < 1e-5 && std::abs(rotX.z) < 1e-5,
          "Quat 90-deg Z rotation");
    const glm::mat3 bm = glm::mat3_cast(glm::normalize(qz));
    const Vec3 &c0 = bm[0], &c1 = bm[1], &c2 = bm[2];
    Quat qBack = glm::quat_cast(glm::mat3(c0, c1, c2));
    Vec3 rotX2 = rotateVec(qBack, {1, 0, 0});
    check(length(rotX - rotX2) < 1e-5f, "Quat toBasis/fromBasis round-trip");
    Mat4 aff = mat4FromColumns(c0 * 2.f, c1 * 3.f, c2 * 0.5f, {4, -2, 7});
    Mat4 inv = inverseAffine(aff);
    Mat4 id = aff * inv;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            check(std::abs(id[col][row] - (col == row ? 1.f : 0.f)) < 1e-5f, "Mat4 inverseAffine");

    // 2. TextureLoader memory decode, flipY, sRGB/linear contract, glTF MR swizzle & bad input
    auto tga = makeTestTga2x2({{{{255, 0, 0, 255}}, {{0, 255, 0, 255}},
                                {{0, 0, 255, 255}}, {{255, 255, 0, 255}}}});
    auto alb = TextureLoader::loadAlbedoMemory(tga, false);
    check(alb.ok() && alb.value->srgb && alb.value->width == 2 && alb.value->height == 2 &&
              alb.value->pixels[0] == 255 && alb.value->pixels[1] == 0,
          "TextureLoader sRGB decode");
    auto linFlip = TextureLoader::loadLinearMemory(tga, true);
    check(linFlip.ok() && !linFlip.value->srgb && linFlip.value->pixels[0] == 0 &&
              linFlip.value->pixels[2] == 255,
          "TextureLoader linear flipY decode");
    auto swiz = TextureLoader::swizzleGltfMetallicRoughness(alb.value);
    // Pixel 1 was (0, 255, 0) -> swizzled R=255 (rough), G=0 (metal); pixel 2 was (0, 0, 255) -> R=0, G=255
    check(swiz && !swiz->srgb && swiz->pixels[4] == 255 && swiz->pixels[5] == 0 &&
              swiz->pixels[8] == 0 && swiz->pixels[9] == 255,
          "TextureLoader glTF metallicRoughness swizzle");
    std::uint8_t junk[4] = {1, 2, 3, 4};
    auto badTex = TextureLoader::loadAlbedoMemory(junk);
    check(!badTex && !badTex.error.empty(), "TextureLoader rejects corrupt bytes cleanly");

    // 3. ObjLoader + MTL multi-material quad & negative-index parsing
    const char *objSrc = R"(
o Crate
usemtl Wood
v -1 0 -1
v  1 0 -1
v  1 2 -1
v -1 2 -1
vt 0 0
vt 1 0
vt 1 1
vt 0 1
f -4/-4 -3/-3 -2/-2 -1/-1
o Trim
usemtl Brass
v 0 2 0
v 1 2 0
v 0 3 0
f 5 6 7
)";
    const char *mtlSrc = R"(
newmtl Wood
Kd 0.8 0.5 0.3
Ns 32
newmtl Brass
Kd 0.9 0.8 0.4
Pr 0.25
Pm 1.0
Ke 0.4 0.2 0.0
)";
    auto objRes = ModelLoader::loadObjMemory(objSrc, mtlSrc);
    check(objRes.ok() && objRes.value->subMeshes.size() == 2 && objRes.value->nodes.size() == 2,
          "ObjLoader multi-material submeshes and nodes");
    check(objRes.value->subMeshes[0].mesh->size() == 6 && objRes.value->subMeshes[0].uvs &&
              objRes.value->subMeshes[0].uvs->size() == 12,
          "ObjLoader quad fan triangulation and UVs");
    check(objRes.value->subMeshes[1].material &&
              std::abs(objRes.value->subMeshes[1].material->metallic - 1.f) < 1e-4f &&
              std::abs(objRes.value->subMeshes[1].material->roughness - .25f) < 1e-4f,
          "ObjLoader MTL PBR parameters");

    // 4. GltfLoader (.glb) + Skeleton + AnimationPlayer SLERP cross-fade & palette math
    auto glbBytes = buildTestSkinnedGlb();
    auto glbRes = ModelLoader::loadGlbMemory(glbBytes);
    check(glbRes.ok(), "GltfLoader binary GLB load");
    const auto &m = *glbRes.value;
    check(m.subMeshes.size() == 1 && m.skeletons.size() == 1 && m.clips.size() == 2,
          "GltfLoader parsed submesh, skeleton and 2 clips");
    check(m.subMeshes[0].material && m.subMeshes[0].material->customAlbedo &&
              m.subMeshes[0].material->customRoughness &&
              m.subMeshes[0].material->metallicRoughnessPacked &&
              m.subMeshes[0].material->customEmissive,
          "GltfLoader parsed embedded PBR textures and packed MR");

    Blank animStage;
    auto hero = m.spawnInto(animStage, "Hero", {2, 0, 0});
    auto *player = hero.getBehavior<AnimationPlayer>();
    check(player != nullptr && player->clipNames().size() == 2,
          "ModelAsset::spawnInto attached AnimationPlayer");
    animStage.tick(1. / 60, {}); // Triggers onStart -> plays clip 0 ("Idle")
    auto tipBone = player->findNode("TipBone");
    check(tipBone.valid(), "AnimationPlayer::findNode locates named glTF bone");

    // Cross-fade from Idle (0 deg) to Bend90 (90 deg around +Z) over 0.2s
    check(player->play("Bend90", false, .2), "AnimationPlayer::play by name");
    animStage.tick(.1, {}); // Halfway blend -> ~45 deg around Z
    Quat midRot = *tipBone.transform().orientation;
    Vec3 midDir = rotateVec(midRot, {0, 1, 0});
    check(std::abs(midDir.x - (-std::sin(pi / 4.))) < .05 &&
              std::abs(midDir.y - std::cos(pi / 4.)) < .05,
          "AnimationPlayer smooth SLERP cross-fade at 50%");

    animStage.tick(.15, {}); // Blend finished -> full 90 deg around Z
    // Find the skinned mesh child and verify palette[1] maps tip (0,2,0) -> (-1,1,0)
    Entity skinnedEnt = player->findNode("BarMesh");
    const auto *skinComp = skinnedEnt.tryGet<SkinnedMeshComponent>();
    check(skinnedEnt.valid() && skinComp && skinComp->palette.size() == 2,
          "SkinnedMeshComponent palette populated");
    Vec3 bentTip = transformPoint(skinComp->palette[1], {0, 2, 0});
    check(std::abs(bentTip.x - (-1.f)) < 1e-4f && std::abs(bentTip.y - 1.f) < 1e-4f &&
              std::abs(bentTip.z) < 1e-4f,
          "Bone skinning palette transforms tip vertex 90 degrees around pivot");

    // 5. AssetCache deduplication + weak-pointer prune()
    auto tmpObj = std::filesystem::temp_directory_path() / "sos_m2_cache_test.obj";
    {
        std::ofstream out(tmpObj);
        out << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    }
    AssetCache cache;
    {
        auto a = cache.model(tmpObj);
        auto b = cache.model(tmpObj);
        check(a.ok() && b.ok() && a.value.get() == b.value.get() && cache.modelEntryCount() == 1,
              "AssetCache deduplicates repeated loads into one shared_ptr");
    }
    cache.prune();
    check(cache.modelEntryCount() == 0, "AssetCache::prune frees unreferenced entries");
    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
}

void milestone3TransparencyParticlesAtmosphere() {
    // 1. OBJ .mtl d/Tr transparency parsing
    const char *glassObj = "usemtl Glass\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    const char *glassMtl = "newmtl Glass\nKd 0.4 0.7 1.0\nd 0.35\n";
    auto objRes = ModelLoader::loadObjMemory(glassObj, glassMtl);
    check(objRes.ok() && objRes.value->subMeshes[0].material &&
              objRes.value->subMeshes[0].material->alphaMode == AlphaMode::Blend &&
              std::abs(objRes.value->subMeshes[0].material->opacity - 0.35f) < 1e-4f,
          "ObjLoader parses MTL d opacity into AlphaMode::Blend");

    // 2. Deterministic ParticleEmitterComponent (burst, floor bounce, expiration, repeatability)
    Blank sA, sB;
    auto makeEmitter = [](Scene &sc) -> Entity {
        auto e = sc.spawn("Sparks", {0, 1.5f, 0});
        auto em = ParticleEmitterComponent::sparks(64);
        em.rate = 0.f;
        em.seed = 777;
        em.bounceFloor = true;
        em.floorY = 0.0;
        em.emitBurst(32);
        e.emplace<ParticleEmitterComponent>(std::move(em));
        return e;
    };
    auto eA = makeEmitter(sA);
    auto eB = makeEmitter(sB);
    for (int i = 0; i < 35; ++i) {
        sA.tick(1. / 60., {});
        sB.tick(1. / 60., {});
    }
    const auto &pA = eA.get<ParticleEmitterComponent>();
    const auto &pB = eB.get<ParticleEmitterComponent>();
    check(!pA.live.empty() && pA.live.size() == pB.live.size(),
          "ParticleEmitterComponent bursts and simulates deterministically");
    for (size_t i = 0; i < pA.live.size(); ++i) {
        check(length(pA.live[i].position - pB.live[i].position) < 1e-6f,
              "Particle simulation bit-exact across identical seeds");
        check(pA.live[i].position.y >= -1e-5f,
              "Particle floor bounce prevents falling below floorY");
    }
    for (int i = 0; i < 120; ++i)
        sA.tick(1. / 60., {});
    check(eA.get<ParticleEmitterComponent>().live.empty(), "Burst particles expire cleanly after lifetimeMax");

    // 3. TrailComponent sampling and age expiration
    Blank trailStage;
    auto comet = trailStage.spawn("Comet", {0, 1, 0});
    auto &cometTrail = comet.emplace<TrailComponent>();
    cometTrail.lifetime = 0.4f;
    cometTrail.minVertexDistance = 0.2f;
    for (int i = 0; i < 12; ++i) {
        comet.transform().position.x = float(i) * 0.25f;
        trailStage.tick(0.02, {});
    }
    check(comet.get<TrailComponent>().points.size() >= 8, "TrailComponent records ribbon points as entity moves");
    comet.get<TrailComponent>().emitting = false;
    for (int i = 0; i < 30; ++i)
        trailStage.tick(0.02, {});
    check(comet.get<TrailComponent>().points.empty(), "TrailComponent expires points cleanly when stopped");

    // 4. TimeOfDay 24-hour atmosphere curve
    SceneLighting noon{}, sunset{}, midnight{};
    TimeOfDay::apply(noon, 12.0);
    TimeOfDay::apply(sunset, 18.1);
    TimeOfDay::apply(midnight, 0.0);
    check(noon.sunDirection.y > 0.85 && noon.sunIntensity > 0.9f, "TimeOfDay noon high bright sun");
    check(sunset.horizonColor.x > sunset.horizonColor.z * 1.5, "TimeOfDay sunset warm horizon");
    check(midnight.sunDirection.y < -0.5 && midnight.sunIntensity < 0.05f && midnight.nightStars,
          "TimeOfDay midnight dark sun and starfield enabled");
}

void milestone4UiInputAndSettings() {
    // 1. HudCanvas measurement & clipping commands
    check(HudCanvas::measureTextWidth("Hello", 2.f) == 58.f, "HudCanvas measureTextWidth exact");
    check(HudCanvas::measureTextHeight(2.f) == 14.f, "HudCanvas measureTextHeight exact");

    // 2. InputMap defaults, rebinding, serialization, conflict detection
    InputMap map = InputMap::defaults();
    check(map.find("Jump") && map.find("Jump")->primary == InputBinding{KeyCode::Space},
          "InputMap defaults Jump -> Space");
    map.bind("Dash", KeyCode::Q, GamepadButton::East);
    check(map.findConflict(KeyCode::Q) == "Dash", "InputMap conflict detection");
    map.rebind("Dash", 0, MouseButton::Right);
    check(map.find("Dash")->primary == InputBinding{MouseButton::Right}, "InputMap rebind mouse");
    check(InputBinding::parse(InputBinding{MouseButton::Right}.serialize()) ==
              InputBinding{MouseButton::Right},
          "InputBinding serialize/parse roundtrip mouse");
    check(InputBinding::parse(InputBinding{GamepadButton::South}.serialize()) ==
              InputBinding{GamepadButton::South},
          "InputBinding serialize/parse roundtrip gamepad");

    // 3. Radial deadzone & trigger calibration
    auto z = applyRadialDeadzone(0.08, 0.08, 0.15f);
    check(z.x == 0.0 && z.y == 0.0, "Radial deadzone suppresses noise inside radius");
    auto diag = applyRadialDeadzone(0.70710678, 0.70710678, 0.20f);
    check(std::abs(diag.x - diag.y) < 1e-6 && std::hypot(diag.x, diag.y) > 0.99,
          "Radial deadzone preserves isotropic full diagonal");
    TriggerCalibrator hidTrig;
    check(std::abs(hidTrig.normalize(-100.f)) < 1e-5f, "HID trigger resting at -100 normalizes to 0");
    check(std::abs(hidTrig.normalize(0.f) - 0.5f) < 1e-5f, "HID trigger halfway normalizes to 0.5");
    check(std::abs(hidTrig.normalize(100.f) - 1.f) < 1e-5f, "HID trigger full normalizes to 1.0");
    TriggerCalibrator xinputTrig;
    check(std::abs(xinputTrig.normalize(0.f)) < 1e-5f &&
              std::abs(xinputTrig.normalize(100.f) - 1.f) < 1e-5f,
          "XInput trigger 0..100 normalizes cleanly");

    // 4. Immediate-mode UiContext: button release-inside vs drag-out, toggle, slider drag, capture
    UiContext ui;
    HudCanvas canvas;
    bool flag = false;
    float speed = 0.5f;
    int clicks = 0;
    int modeIdx = 0;
    constexpr std::array<std::string_view, 3> opts{"Low", "Med", "High"};

    auto runUi = [&](UiInput in) {
        canvas.items.clear();
        ui.beginFrame(canvas, in);
        if (ui.buttonAt("btn", {20, 20, 120, 30}, "Click"))
            ++clicks;
        ui.toggleAt("tog", {20, 60, 160, 28}, "Bloom", flag);
        ui.sliderAt("sld", {20, 100, 200, 34}, "Speed", speed, 0.f, 2.f);
        ui.cycleAt("cyc", {20, 145, 220, 28}, "Quality", modeIdx, opts);
        ui.endFrame();
    };
    auto makeMouseUi = [](float mx, float my, bool down, bool pressed, bool released) {
        UiInput in;
        in.mouseX = mx;
        in.mouseY = my;
        in.mouseDown = down;
        in.mousePressed = pressed;
        in.mouseReleased = released;
        return in;
    };
    // Press inside button, release inside -> triggers once
    runUi(makeMouseUi(60, 35, true, true, false));
    check(clicks == 0 && ui.wantCaptureMouse(), "Button does not fire on press alone and captures mouse");
    runUi(makeMouseUi(60, 35, false, false, true));
    check(clicks == 1, "Button triggers cleanly on click-release inside bounds");
    // Press inside button, drag outside before release -> cancels
    runUi(makeMouseUi(60, 35, true, true, false));
    runUi(makeMouseUi(300, 300, false, false, true));
    check(clicks == 1, "Button cancels when released outside bounds");
    // Toggle flip
    runUi(makeMouseUi(80, 74, true, true, false));
    runUi(makeMouseUi(80, 74, false, false, true));
    check(flag, "Toggle flips boolean on click");
    // Slider drag continues even with vertical drift outside slider bounds
    runUi(makeMouseUi(20, 120, true, true, false));
    runUi(makeMouseUi(170, 260, true, false, false)); // 75% across [20..220] -> 1.5
    check(std::abs(speed - 1.5f) < 0.05f, "Slider tracks horizontal drag despite vertical drift");
    runUi(makeMouseUi(170, 260, false, false, true));
    // Cycle forward
    runUi(makeMouseUi(225, 159, true, true, false));
    runUi(makeMouseUi(225, 159, false, false, true));
    check(modeIdx == 1, "Cycle advances option index");
    check(ui.wantsMouseAt(60, 35) && !ui.wantsMouseAt(500, 500),
          "wantsMouseAt accurately distinguishes UI bounds vs world");

    // 5. SettingsMenu & SettingsCodec roundtrip + corrupt-line resilience
    GraphicsSettings gfx;
    gfx.renderScale = 0.75f;
    gfx.antialiasing = Antialiasing::Msaa4;
    gfx.vsync = false;
    gfx.frameCap = 120;
    gfx.depthPrePass = true;
    SettingsAudioState aud;
    aud.volumes[0] = 0.8f;
    aud.muted[2] = true;
    aud.reverb = ReverbPreset::Hall;
    map.mouseSensitivity = 1.75f;
    map.invertLookY = true;
    map.gamepadDeadzone = 0.22f;

    std::string cfg = SettingsCodec::serialize(gfx, aud, map) + "\n# comment\ngarbage_line_no_eq\n";
    GraphicsSettings gfx2;
    SettingsAudioState aud2;
    InputMap map2 = InputMap::defaults();
    check(SettingsCodec::parse(cfg, gfx2, aud2, map2), "SettingsCodec parses serialized config");
    check(std::abs(gfx2.renderScale - 0.75f) < 1e-4f && gfx2.antialiasing == Antialiasing::Msaa4 &&
              !gfx2.vsync && gfx2.frameCap == 120 && gfx2.depthPrePass,
          "SettingsCodec roundtrips GraphicsSettings");
    check(std::abs(aud2.volumes[0] - 0.8f) < 1e-4f && aud2.muted[2] &&
              aud2.reverb == ReverbPreset::Hall,
          "SettingsCodec roundtrips Audio settings");
    check(std::abs(map2.mouseSensitivity - 1.75f) < 1e-4f && map2.invertLookY &&
              std::abs(map2.gamepadDeadzone - 0.22f) < 1e-4f &&
              map2.find("Dash") && map2.find("Dash")->primary == InputBinding{MouseButton::Right},
          "SettingsCodec roundtrips Controls and custom InputMap bindings");

    // Headless SettingsMenu draw + key-rebind capture + strict 0-overlap / 0-clip layout audit
    SettingsMenu menu;
    menu.open = true;
    check(!menu.pauseSimulation, "SettingsMenu keeps world running live behind overlay by default");
    menu.listeningAction = "Jump";
    menu.listeningSlot = 0;
    check(menu.applyCapturedBinding(map2, KeyCode::F) && !menu.isListening() &&
              map2.find("Jump")->primary == InputBinding{KeyCode::F},
          "SettingsMenu applies captured key rebind cleanly");

    auto assertNoTextOverlapsOrClips = [&](const HudCanvas &c) {
        struct Box { float x0, y0, x1, y1; };
        std::vector<Box> boxes;
        std::vector<Box> clips;
        for (const auto &it : c.items) {
            if (it.kind == HudItemKind::PushClip) {
                Box cl{it.x, it.y, it.x + it.w, it.y + it.h};
                if (!clips.empty()) {
                    cl.x0 = std::max(cl.x0, clips.back().x0);
                    cl.y0 = std::max(cl.y0, clips.back().y0);
                    cl.x1 = std::min(cl.x1, clips.back().x1);
                    cl.y1 = std::min(cl.y1, clips.back().y1);
                }
                clips.push_back(cl);
            } else if (it.kind == HudItemKind::PopClip) {
                if (!clips.empty())
                    clips.pop_back();
            } else if (it.kind == HudItemKind::Text && !it.label.empty()) {
                float tw = HudCanvas::measureTextWidth(it.label, it.scale);
                float th = 8.f * it.scale;
                Box tb{it.x, it.y, it.x + tw, it.y + th};
                if (!clips.empty()) {
                    const auto &cl = clips.back();
                    check(tb.x0 >= cl.x0 - 1.f && tb.x1 <= cl.x1 + 1.f &&
                              tb.y0 >= cl.y0 - 1.f && tb.y1 <= cl.y1 + 1.f,
                          "UI text clipped outside its panel bounds");
                }
                boxes.push_back(tb);
            }
        }
        for (size_t i = 0; i < boxes.size(); ++i) {
            for (size_t j = i + 1; j < boxes.size(); ++j) {
                const auto &a = boxes[i], &b = boxes[j];
                bool overlaps = a.x0 < b.x1 && a.x1 > b.x0 && a.y0 < b.y1 && a.y1 > b.y0;
                check(!overlaps, "UI text bounding boxes must never overlap");
            }
        }
    };

    std::optional<float> chosenScale = 1.f;
    Antialiasing chosenAa = Antialiasing::Off;
    bool statsOverlay = false;
    SceneLighting lighting;
    lighting.shadows = true;
    lighting.post.bloom = true;
    lighting.post.ambientOcclusion = true;
    gfx2.dynamicResolution = true;
    gfx2.vsync = false;
    gfx2.settingsPath = "sos.cfg";
    for (int tab = 0; tab < 4; ++tab) {
        menu.activeTab = tab;
        canvas.items.clear();
        UiInput tabIn;
        tabIn.mouseX = 590.f;
        tabIn.mouseY = 370.f;
        tabIn.windowWidth = 1280.f;
        tabIn.windowHeight = 760.f;
        ui.beginFrame(canvas, tabIn);
        menu.draw(ui, gfx2, chosenScale, chosenAa, statsOverlay, lighting, aud2, map2, true,
                  "Test Pad");
        ui.endFrame();
        check(canvas.items.size() > 15, "SettingsMenu emits rich UI items for all 4 tabs");
        assertNoTextOverlapsOrClips(canvas);
    }
}

void milestone5PhysicsAiAndSerialization() {
    // 1. Collision layers, Enter/Stay/Exit lifecycle, and destroy-inside-trigger safety
    struct ContactLog {
        int colEnter = 0, colStay = 0, colExit = 0;
        int trigEnter = 0, trigStay = 0, trigExit = 0;
        std::uint64_t lastExitOther = 999999;
    };
    class Logger final : public Behavior {
        ContactLog &log;

      public:
        explicit Logger(ContactLog &l) : log(l) {}
        void onCollisionEnter(Entity *) override { ++log.colEnter; }
        void onCollisionStay(Entity *) override { ++log.colStay; }
        void onCollisionExit(Entity *o) override {
            ++log.colExit;
            log.lastExitOther = o ? o->uuid() : 0;
        }
        void onTriggerEnter(Entity *) override { ++log.trigEnter; }
        void onTriggerStay(Entity *) override { ++log.trigStay; }
        void onTriggerExit(Entity *o) override {
            ++log.trigExit;
            log.lastExitOther = o ? o->uuid() : 0;
        }
    };

    Blank s1;
    ContactLog zoneLog, shieldLog;
    auto zone = s1.spawn("Zone", {0, 0, 0});
    zone.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, {}, 1.5, 0, true,
                                                    PhysicsLayer::Trigger, PhysicsLayer::Player});
    zone.attach<Logger>(zoneLog);

    auto shield = s1.spawn("Shield", {0, 0, 0});
    shield.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1, 1, 1}, 0.5, 0, false,
                                                      PhysicsLayer::World, PhysicsLayer::Enemy}); // Ignores Player
    shield.attach<Logger>(shieldLog);

    auto player = s1.spawn("Player", {0, 0, 0});
    player.emplace<ColliderComponent>(ColliderComponent{Shape::Sphere, {}, 0.5, 0, false,
                                                      PhysicsLayer::Player, PhysicsLayer::All});
    player.emplace<RigidBodyComponent>(RigidBodyComponent{{}, 1.0, 0.0});

    s1.tick(1. / 60., {});
    check(zoneLog.trigEnter == 1 && zoneLog.trigStay == 0 && zoneLog.trigExit == 0,
          "M5 TriggerEnter fires on first contact");
    check(shieldLog.colEnter == 0, "M5 Symmetrical layer mask blocks unmasked solid collision");

    s1.tick(1. / 60., {});
    check(zoneLog.trigEnter == 1 && zoneLog.trigStay >= 1 && zoneLog.trigExit == 0,
          "M5 TriggerStay fires while remaining inside trigger");

    // Move player out of trigger -> TriggerExit
    player.transform().position = {5, 0, 0};
    s1.tick(1. / 60., {});
    check(zoneLog.trigExit == 1 && zoneLog.lastExitOther == player.uuid(),
          "M5 TriggerExit fires with other entity when separating");

    // Re-enter and destroy player inside trigger -> surviving zone receives TriggerExit(nullptr)
    player.transform().position = {0, 0, 0};
    s1.tick(1. / 60., {});
    check(zoneLog.trigEnter == 2, "M5 TriggerEnter fires again on re-entry");
    player.destroy();
    s1.tick(1. / 60., {});
    check(zoneLog.trigExit == 2 && zoneLog.lastExitOther == 0,
          "M5 Destroying entity inside trigger fires TriggerExit(nullptr) cleanly");

    // 2. 3D OBB Colliders (45-deg wall raycast, 25-deg ramp grounding, OBB-OBB SAT, parented static OBB)
    Blank s2;
    auto wall = s2.spawn("AngledWall", {0, 1, 0});
    wall.transform().rotation = {0, float(pi / 4.0), 0};
    wall.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {3.0, 1.0, 0.2}, 0.5, 0, false,
                                                    PhysicsLayer::World, PhysicsLayer::All});
    // Ray straight through origin hits the angled wall; ray at empty AABB corner misses!
    auto hitWall = s2.physics->raycast(s2, {{0, 1, 5}, {0, 0, -1}}, 12.0, PhysicsLayer::World);
    check(hitWall && hitWall->entity == wall.uuid() && std::abs(hitWall->normal.x) > 0.5,
          "M5 Raycast hits 45-deg rotated OBB with rotated surface normal");
    auto hitWallEdge =
        s2.physics->raycast(s2, {{2.0, 1, 5}, {0, 0, -1}}, 12.0, PhysicsLayer::World);
    check(hitWallEdge && std::abs(hitWallEdge->point.z - (-2.0)) < 0.45,
          "M5 Raycast respects exact OBB slab rather than enclosing AABB");
    auto missEmpty = s2.physics->raycast(s2, {{2.0, 1, 2.0}, {0, 1, 0}}, 5.0);
    check(!missEmpty, "M5 Raycast misses empty corner of 45-deg OBB's enclosing AABB");

    // Capsule landing on pitched OBB ramp -> grounded with tilted normal
    Blank sRamp;
    auto ramp = sRamp.spawn("Ramp", {0, 0, 0});
    ramp.transform().rotation = {0.40f, 0, 0}; // ~23 deg slope
    ramp.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {3.0, 0.25, 4.0}});
    auto walker = sRamp.spawn("Walker", {0, 1.3f, 0});
    walker.emplace<ColliderComponent>(ColliderComponent{Shape::Capsule, {}, 0.35, 0.45});
    walker.emplace<RigidBodyComponent>(RigidBodyComponent{{}, 1.0, 1.0, 0.8, 0.0});
    for (int i = 0; i < 40; ++i)
        sRamp.tick(1. / 60., {});
    check(walker.get<RigidBodyComponent>().grounded && walker.transform().position.y > 0.4f,
          "M5 Capsule stands grounded cleanly on pitched OBB ramp");

    // Parented static OBB collider must keep its local offset after physics ticks
    Blank sParent;
    auto hinge = sParent.spawn("Hinge", {5, 1, -2});
    auto door = sParent.spawn("Door", {1.5f, 0, 0});
    door.setParent(hinge.uuid());
    door.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1.5, 1.0, 0.15}});
    sParent.tick(1. / 60., {});
    check(length(door.transform().position - Vec3{1.5f, 0, 0}) < 1e-6f,
          "M5 Parented static OBB retains local transform across physics ticks");

    // 3. Volumetric Sweeps (sphereCast rounded corner, razor-thin capsuleCast, CameraRig avoidance)
    Blank sSweep;
    auto thinWall = sSweep.spawn("ThinWall", {0, 1, 0});
    thinWall.transform().rotation = {0, 0.3f, 0};
    thinWall.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {2.0, 1.5, 0.02}, 0.5, 0, false,
                                                        PhysicsLayer::World, PhysicsLayer::All});
    auto capHit = sSweep.physics->capsuleCast(sSweep, {{0, 1, 4}, {0, 0, -1}}, 0.3, 0.5, 10.0,
                                              PhysicsLayer::World);
    check(capHit && capHit->entity == thinWall.uuid() && capHit->distance > 3.2 && capHit->distance < 4.0,
          "M5 capsuleCast catches 0.04m thin rotated wall with zero tunneling");

    // Rounded Minkowski corner check
    Blank sCorner;
    auto cube = sCorner.spawn("Cube", {0, 0, 0});
    cube.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1, 1, 1}});
    auto cornerMiss = sCorner.physics->sphereCast(sCorner, {{1.4, 0, 5}, {0, 0, -1}}, 0.5, 10.0);
    check(cornerMiss.has_value(), "M5 sphereCast hits box edge within 0.5 radius");
    auto trueMiss = sCorner.physics->sphereCast(sCorner, {{1.42, 1.42, 5}, {0, 0, -1}}, 0.5, 10.0);
    check(!trueMiss.has_value(),
          "M5 sphereCast uses rounded Minkowski corner (no false inflated-AABB hit)");

    // CameraRig automatic wall avoidance
    Blank sCam;
    auto hero = sCam.spawn("Hero", {0, 0, 0});
    hero.emplace<ColliderComponent>(ColliderComponent{Shape::Capsule, {}, 0.35, 0.45, false,
                                                    PhysicsLayer::Player, PhysicsLayer::All});
    auto blocker = sCam.spawn("Blocker", {0, 1.5f, 3.0});
    blocker.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {4.0, 2.5, 0.25}, 0.5, 0, false,
                                                       PhysicsLayer::World, PhysicsLayer::All});
    sCam.cameraTarget = hero.uuid();
    sCam.rig.mode = CameraMode::ThirdPerson;
    sCam.rig.followOffset = {0, 2.0, 7.0};
    sCam.rig.avoidCollisions = true;
    sCam.tick(1. / 60., {});
    check(sCam.rig.camera.position.z < 2.8,
          "M5 CameraRig::avoidCollisions pulls camera in front of intervening wall");

    // 4. 3D Recast & Detour NavMesh baking, pathfinding, and dtCrowd NavAgentComponent steering
    Blank sNav;
    auto navFloor = sNav.spawn("NavFloor", {0, -0.5, 0});
    navFloor.transform().scale = {24.0, 1.0, 24.0};
    {
        MeshComponent mc;
        mc.asset = PrimitiveFactory::createCube();
        navFloor.emplace<MeshComponent>(std::move(mc));
    }
    auto navWall = sNav.spawn("NavWall", {0, 1.0, 0});
    navWall.transform().scale = {0.8, 2.0, 6.0};
    {
        MeshComponent mc;
        mc.asset = PrimitiveFactory::createCube();
        navWall.emplace<MeshComponent>(std::move(mc));
    }
    auto nav = NavMesh::bakeFromScene(sNav);
    check(nav && nav->valid(), "M5 Recast/Detour NavMesh bakes 3D floor + obstacle cleanly");
    auto p1 = nav->findPath({-5, 0, 0}, {5, 0, 0});
    check(!p1.empty(), "M5 Recast/Detour finds path around 3D wall obstacle");

    sNav.navMesh = nav;
    auto bot = sNav.spawn("Bot", {-4, 0, 0});
    auto &na = bot.emplace<NavAgentComponent>();
    na.maxSpeed = 6.0f;
    na.setDestination({4, 0, 0});
    for (int i = 0; i < 180; ++i)
        sNav.tick(1. / 60., {});
    check(bot.transform().position.x > 0.0,
          "M5 dtCrowd NavAgentComponent steers entity cleanly around obstacle toward goal");

    // 5. JSON SceneSerializer full roundtrip & malformed input handling
    Blank sSrc;
    sSrc.lighting.sunIntensity = 1.42f;
    sSrc.lighting.post.bloom = true;
    sSrc.lighting.post.exposure = 1.35f;
    sSrc.lighting.heightFogDensity = 0.03f;
    sSrc.rig.mode = CameraMode::ThirdPerson;
    sSrc.rig.avoidCollisions = true;

    auto rootEnt = sSrc.spawn("Fortress", {2, 1, -3});
    rootEnt.transform().rotation = {0.1f, 0.8f, 0.0f};
    auto &rMesh = rootEnt.emplace<MeshComponent>();
    rMesh.asset = PrimitiveFactory::createCube();
    rMesh.material = MaterialAsset::glass({0.3, 0.7, 1.0}, 0.4f, 0.08f);
    rootEnt.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {2, 1, 2}, 0.5, 0, false,
                                                       PhysicsLayer::World, PhysicsLayer::Player});
    rootEnt.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire(1.2f));
    rootEnt.emplace<PointLightComponent>(PointLightComponent{{1.0, 0.6, 0.2}, 3.5f, 12.f});

    auto childEnt = sSrc.spawn("Banner", {0, 2.5f, 0});
    childEnt.setParent(rootEnt.uuid());
    childEnt.emplace<MeshComponent>().asset = PrimitiveFactory::createSphere();
    childEnt.emplace<TrailComponent>().emission = 5.0f;
    sSrc.cameraTarget = rootEnt.uuid();

    std::string json = SceneSerializer::serialize(sSrc);
    Blank sDst;
    auto res = SceneSerializer::deserialize(json, sDst);
    check(res.ok && res.entitiesLoaded == 2, "M5 SceneSerializer deserializes all entities");
    check(std::abs(sDst.lighting.sunIntensity - 1.42f) < 1e-4f && sDst.lighting.post.bloom &&
              std::abs(sDst.lighting.post.exposure - 1.35f) < 1e-4f && sDst.rig.avoidCollisions,
          "M5 SceneSerializer restores lighting, PostSettings, and CameraRig");
    Entity dstRoot, dstChild;
    for (const auto &e : sDst.entities()) {
        if (e.name() == "Fortress") dstRoot = e;
        if (e.name() == "Banner") dstChild = e;
    }
    check(dstRoot && dstChild && dstChild.parentId() == dstRoot.uuid() &&
              sDst.cameraTarget == dstRoot.uuid(),
          "M5 SceneSerializer preserves parent-child hierarchy and cameraTarget remap");
    const auto *dMesh = dstRoot.tryGet<MeshComponent>();
    check(dMesh && dMesh->asset == PrimitiveFactory::createCube() &&
              dMesh->material && dMesh->material->alphaMode == AlphaMode::Blend &&
              dstRoot.has<ColliderComponent>() &&
              dstRoot.get<ColliderComponent>().layer == PhysicsLayer::World &&
              dstRoot.has<ParticleEmitterComponent>() && dstRoot.has<PointLightComponent>() &&
              dstChild.has<TrailComponent>(),
          "M5 SceneSerializer preserves primitives, PBR/glass materials, colliders, lights, particles & trails");
    auto bad = SceneSerializer::deserialize("{not valid json", sDst);
    check(!bad.ok && !bad.error.empty(), "M5 SceneSerializer rejects malformed JSON safely");
}

void phase1SecurityAndHardening() {
    using namespace sos;

    // 1. AssetPaths::resolveWithin blocks path traversal, absolute, drive, UNC & percent-encoded escapes
    auto tmpRoot = std::filesystem::temp_directory_path() / "sos_phase1_sandbox_test";
    std::error_code ec;
    std::filesystem::create_directories(tmpRoot / "sub", ec);
    check(AssetPaths::resolveWithin(tmpRoot, "sub/tex.png").has_value(),
          "AssetPaths::resolveWithin accepts normal relative path");
    check(AssetPaths::resolveWithin(tmpRoot, "sub\\tex.png").has_value(),
          "AssetPaths::resolveWithin normalizes Windows backslash separators");
    check(!AssetPaths::resolveWithin({}, "sub/tex.png").has_value(),
          "AssetPaths::resolveWithin rejects empty baseDir");
    check(!AssetPaths::resolveWithin(tmpRoot, "../secret.txt").has_value(),
          "AssetPaths::resolveWithin rejects .. traversal");
    check(!AssetPaths::resolveWithin(tmpRoot, "%2e%2e%2fsecret.txt", true).has_value(),
          "AssetPaths::resolveWithin rejects percent-encoded .. traversal");
    check(!AssetPaths::resolveWithin(tmpRoot, "/etc/passwd").has_value(),
          "AssetPaths::resolveWithin rejects absolute POSIX path");
    check(!AssetPaths::resolveWithin(tmpRoot, "C:\\Windows\\win.ini").has_value(),
          "AssetPaths::resolveWithin rejects Windows drive path");
    check(!AssetPaths::resolveWithin(tmpRoot, "\\\\attacker\\share\\leak.png").has_value(),
          "AssetPaths::resolveWithin rejects Windows UNC SMB path");
    std::filesystem::remove_all(tmpRoot, ec);

    // 2. GltfLoader rejects negative byteOffset/count wrap (OOB) and cyclic node graphs (stack overflow)
    auto makeGlb = [](std::string_view jsonStr, const std::vector<std::uint8_t> &bin) {
        std::string padded(jsonStr);
        while (padded.size() % 4 != 0) padded.push_back(' ');
        std::vector<std::uint8_t> binPad = bin;
        while (binPad.size() % 4 != 0) binPad.push_back(0);
        std::uint32_t total =
            12u + 8u + std::uint32_t(padded.size()) +
            (binPad.empty() ? 0u : (8u + std::uint32_t(binPad.size())));
        std::vector<std::uint8_t> out;
        auto pushU32 = [&](std::uint32_t v) {
            out.push_back(std::uint8_t(v & 0xFFu));
            out.push_back(std::uint8_t((v >> 8) & 0xFFu));
            out.push_back(std::uint8_t((v >> 16) & 0xFFu));
            out.push_back(std::uint8_t((v >> 24) & 0xFFu));
        };
        pushU32(0x46546C67u);
        pushU32(2u);
        pushU32(total);
        pushU32(std::uint32_t(padded.size()));
        pushU32(0x4E4F534Au);
        out.insert(out.end(), padded.begin(), padded.end());
        if (!binPad.empty()) {
            pushU32(std::uint32_t(binPad.size()));
            pushU32(0x004E4942u);
            out.insert(out.end(), binPad.begin(), binPad.end());
        }
        return out;
    };

    std::vector<std::uint8_t> triBin(36, 0);
    auto negOffsetGlb = makeGlb(
        R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":-16,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}]})",
        triBin);
    auto negRes = ModelLoader::loadGlbMemory(negOffsetGlb);
    check(!negRes.ok(), "GltfLoader rejects negative byteOffset signed-to-unsigned wrap");

    auto cyclicGlb = makeGlb(
        R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
        R"("nodes":[{"name":"A","mesh":0,"children":[1]},{"name":"B","children":[0]}]})",
        triBin);
    auto cycRes = ModelLoader::loadGlbMemory(cyclicGlb);
    check(!cycRes.ok(), "GltfLoader rejects cyclic node hierarchy without stack overflow");

    auto selfParentGlb = makeGlb(
        R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
        R"("nodes":[{"name":"Self","mesh":0,"children":[0]}]})",
        triBin);
    check(!ModelLoader::loadGlbMemory(selfParentGlb).ok(), "GltfLoader rejects self-parenting node");

    // 3. ModelAsset::recomputeBounds handles cyclic nodes iteratively & computes accurate off-center radius
    {
        ModelAsset asset;
        SubMesh sm;
        sm.mesh = std::make_shared<Mesh>(
            Mesh{{-10.f, 0.f, 0.f, 0, 1, 0, 1, 1, 1}, {0.f, 10.f, 0.f, 0, 1, 0, 1, 1, 1}});
        asset.subMeshes.push_back(sm);
        asset.recomputeBounds();
        check(asset.boundingRadius > 14.0,
              "ModelAsset::recomputeBounds computes corner radius (>= sqrt(200)) for off-center AABB");
        ModelNode n0, n1;
        n0.parentIndex = 1;
        n1.parentIndex = 0;
        n0.subMeshes = {0};
        asset.nodes = {n0, n1};
        asset.recomputeBounds(); // Must not stack overflow
        check(std::isfinite(asset.boundingRadius), "ModelAsset::recomputeBounds survives cyclic nodes");
    }

    // 4. Scene::clear() inside Behavior::onUpdate and onTriggerEnter/Exit does not UAF
    {
        struct ClearOnUpdate final : Behavior {
            int *fired = nullptr;
            explicit ClearOnUpdate(int *f) : fired(f) {}
            void onUpdate(double) override {
                ++(*fired);
                scene().clear();
            }
        };
        struct Blank2 final : Scene {
            void build() override {}
        } sc;
        int fired = 0;
        sc.spawn("A").attach<ClearOnUpdate>(&fired);
        sc.spawn("B").attach<ClearOnUpdate>(&fired);
        sc.tick(1. / 60., {});
        check(fired == 1 && sc.entities().empty(),
              "Scene::clear() inside Behavior::onUpdate aborts cleanly without UAF");

        struct ClearOnTrigger final : Behavior {
            int *enters = nullptr;
            explicit ClearOnTrigger(int *e) : enters(e) {}
            void onTriggerEnter(Entity *) override {
                ++(*enters);
                scene().clear();
            }
        };
        int enters = 0;
        auto ta = sc.spawn("TA", {0, 0, 0});
        ta.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1, 1, 1}, 0.5, 0., true});
        ta.attach<ClearOnTrigger>(&enters);
        auto tb = sc.spawn("TB", {0.2f, 0, 0});
        tb.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1, 1, 1}, 0.5, 0., false});
        tb.emplace<RigidBodyComponent>(RigidBodyComponent{{}, 1.0, 1.0, 0.0, 0.0});
        sc.tick(1. / 60., {});
        check(enters == 1 && sc.entities().empty(),
              "Scene::clear() inside onTriggerEnter does not UAF or leave stale contacts");
    }

    // 5. AnimationPlayer rejects NaN/Inf speed and handles unsorted keyframes without OOB read
    {
        auto asset = std::make_shared<ModelAsset>();
        ModelNode node;
        node.name = "Root";
        asset->nodes.push_back(node);
        AnimationClip clip;
        clip.name = "Spin";
        clip.duration = 1.0;
        NodeChannel ch;
        ch.nodeIndex = 0;
        // Deliberately unsorted timestamps to verify sampleVec3/sampleQuat bounds safety
        ch.positions = {{0.8, {1, 0, 0}}, {0.2, {2, 0, 0}}, {0.5, {3, 0, 0}}};
        ch.rotations = {{0.9, Quat{1, 0, 0, 0}}, {0.1, Quat{1, 0, 0, 0}}};
        clip.channels.push_back(ch);
        asset->clips.push_back(clip);

        struct Blank3 final : Scene {
            void build() override {}
        } sc;
        Entity root = asset->spawnInto(sc, "Rig");
        auto *anim = root.getBehavior<AnimationPlayer>();
        check(anim != nullptr, "AnimationPlayer attached to animated ModelAsset");
        anim->setSpeed(std::numeric_limits<float>::quiet_NaN());
        check(std::isfinite(anim->speed()), "AnimationPlayer::setSpeed ignores NaN");
        anim->setSpeed(std::numeric_limits<float>::infinity());
        check(std::isfinite(anim->speed()), "AnimationPlayer::setSpeed ignores Inf");
        sc.tick(1. / 60., {});
    }

    // 6. JoltWorld::overlapBox handles query safely
    {
        struct Blank4 final : Scene {
            void build() override {}
        } sc;
        auto box = sc.spawn("Box", {0, 0, 0});
        box.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {1, 1, 1}});
        auto hits = sc.physics->overlapBox(sc, {100.f, 0, 0}, {1, 1, 1});
        check(hits.empty(), "JoltWorld::overlapBox returns empty for distant query center");
    }

    // 7. Signal::notify survives owner destruction inside callback
    {
        auto sig = std::make_unique<Signal<int>>();
        int called = 0;
        auto sub1 = sig->observe([&](int) {
            ++called;
            sig.reset(); // Destroy owner mid-dispatch!
        });
        auto sub2 = sig->observe([&](int) { ++called; });
        sig->notify(42);
        check(called == 2 && !sig, "Signal::notify pins slots and survives owner destruction");
    }

    // 8. SettingsCodec rejects NaN floats without poisoning settings
    {
        GraphicsSettings gfx;
        SettingsAudioState aud;
        InputMap map = InputMap::defaults();
        std::string poisoned = "[graphics]\nrenderScale=nan\n[audio]\nbus0Volume=nan\n"
                               "[controls]\nmouseSensitivity=nan\ngamepadDeadzone=inf\n";
        SettingsCodec::parse(poisoned, gfx, aud, map);
        check(std::isfinite(aud.volumes[0]) && std::isfinite(map.mouseSensitivity) &&
                  std::isfinite(map.gamepadDeadzone),
              "SettingsCodec rejects NaN/Inf values without poisoning audio/camera/gamepad");
    }
}

std::vector<std::uint8_t> makeMinimalValidTtf() {
    // Minimal 7-table TrueType font (cmap, glyf, head, hhea, hmtx, loca, maxp) with 2 glyphs:
    // glyph 0 (.notdef) and glyph 1 (filled box for printable ASCII 0x21..0x7E), space = 0x20.
    auto put16 = [](std::vector<std::uint8_t> &b, std::uint16_t v) {
        b.push_back(std::uint8_t((v >> 8) & 0xFF));
        b.push_back(std::uint8_t(v & 0xFF));
    };
    auto put32 = [](std::vector<std::uint8_t> &b, std::uint32_t v) {
        b.push_back(std::uint8_t((v >> 24) & 0xFF));
        b.push_back(std::uint8_t((v >> 16) & 0xFF));
        b.push_back(std::uint8_t((v >> 8) & 0xFF));
        b.push_back(std::uint8_t(v & 0xFF));
    };

    // head (54 bytes): unitsPerEm=1000, indexToLocFormat=0 (short offsets)
    std::vector<std::uint8_t> head(54, 0);
    auto set16 = [](std::vector<std::uint8_t> &b, std::size_t off, std::uint16_t v) {
        b[off] = std::uint8_t((v >> 8) & 0xFF);
        b[off + 1] = std::uint8_t(v & 0xFF);
    };
    auto set32 = [](std::vector<std::uint8_t> &b, std::size_t off, std::uint32_t v) {
        b[off] = std::uint8_t((v >> 24) & 0xFF);
        b[off + 1] = std::uint8_t((v >> 16) & 0xFF);
        b[off + 2] = std::uint8_t((v >> 8) & 0xFF);
        b[off + 3] = std::uint8_t(v & 0xFF);
    };
    set32(head, 0, 0x00010000u);
    set32(head, 12, 0x5F0F3CF5u); // magicNumber
    set16(head, 18, 1000u);       // unitsPerEm
    set16(head, 40, 600u);        // xMax
    set16(head, 42, 800u);        // yMax
    set16(head, 50, 0u);          // indexToLocFormat = short

    // hhea (36 bytes): ascent=800, descent=-200, numberOfHMetrics=2
    std::vector<std::uint8_t> hhea(36, 0);
    set32(hhea, 0, 0x00010000u);
    set16(hhea, 4, 800u);
    set16(hhea, 6, std::uint16_t(std::int16_t(-200)));
    set16(hhea, 34, 2u);

    // maxp (6 bytes): version 0.5 or 1.0 (32 bytes), numGlyphs=2
    std::vector<std::uint8_t> maxp(32, 0);
    set32(maxp, 0, 0x00010000u);
    set16(maxp, 4, 2u);

    // hmtx (8 bytes): 2 glyphs, advanceWidth=600, lsb=50
    std::vector<std::uint8_t> hmtx;
    put16(hmtx, 500u); put16(hmtx, 0u);
    put16(hmtx, 600u); put16(hmtx, 50u);

    // glyf: glyph 0 empty (0 bytes), glyph 1 simple square contour (100,0)-(500,0)-(500,700)-(100,700)
    std::vector<std::uint8_t> glyf;
    put16(glyf, 1u);   // numberOfContours = 1
    put16(glyf, 100u); // xMin
    put16(glyf, 0u);   // yMin
    put16(glyf, 500u); // xMax
    put16(glyf, 700u); // yMax
    put16(glyf, 3u);   // endPtsOfContours[0] = 3 (4 points)
    put16(glyf, 0u);   // instructionLength = 0
    // Flags: 4 on-curve points using 16-bit signed deltas (bit 0 = on-curve)
    for (int i = 0; i < 4; ++i)
        glyf.push_back(0x01u);
    // x deltas: +100, +400, 0, -400
    put16(glyf, 100u);
    put16(glyf, 400u);
    put16(glyf, 0u);
    put16(glyf, std::uint16_t(std::int16_t(-400)));
    // y deltas: 0, 0, +700, 0
    put16(glyf, 0u);
    put16(glyf, 0u);
    put16(glyf, 700u);
    put16(glyf, 0u);
    while (glyf.size() % 4 != 0)
        glyf.push_back(0u);

    // loca (short format, 3 entries: glyph0=0, glyph1=0, end=glyf.size()/2)
    std::vector<std::uint8_t> loca;
    put16(loca, 0u);
    put16(loca, 0u);
    put16(loca, std::uint16_t(glyf.size() / 2));

    // cmap: platform 3, encoding 1, format 4 mapping [0x21..0x7E] -> glyph 1, [0xFFFF] -> 0
    std::vector<std::uint8_t> cmap;
    put16(cmap, 0u);  // version
    put16(cmap, 1u);  // numTables
    put16(cmap, 3u);  // platformID = Windows
    put16(cmap, 1u);  // encodingID = Unicode BMP
    put32(cmap, 12u); // offset to subtable
    // Format 4 subtable (2 segments: 0x21..0x7E and 0xFFFF)
    const std::uint16_t segCount = 2;
    const std::uint16_t subLen = std::uint16_t(16 + segCount * 8);
    put16(cmap, 4u);            // format
    put16(cmap, subLen);        // length
    put16(cmap, 0u);            // language
    put16(cmap, segCount * 2);  // segCountX2
    put16(cmap, 4u);            // searchRange
    put16(cmap, 1u);            // entrySelector
    put16(cmap, 0u);            // rangeShift
    put16(cmap, 0x7Eu);         // endCode[0]
    put16(cmap, 0xFFFFu);       // endCode[1]
    put16(cmap, 0u);            // reservedPad
    put16(cmap, 0x21u);         // startCode[0]
    put16(cmap, 0xFFFFu);       // startCode[1]
    // idDelta: map every codepoint in [0x21..0x7E] -> glyph 1 via glyphIdArray? No, simpler:
    // use format 4 idDelta = 1 - 0x21 for single char 'A' (0x41) -> 1 - 0x41 = -64, and let's map
    // 0x41..0x41 -> glyph 1 so 'A' has exact glyph 1!
    cmap[cmap.size() - 8] = 0x00u; cmap[cmap.size() - 7] = 0x41u; // endCode[0] = 'A'
    cmap[cmap.size() - 4] = 0x00u; cmap[cmap.size() - 3] = 0x41u; // startCode[0] = 'A'
    put16(cmap, std::uint16_t(std::int16_t(1 - 0x41))); // idDelta[0]
    put16(cmap, 1u);                                    // idDelta[1]
    put16(cmap, 0u);                                    // idRangeOffset[0]
    put16(cmap, 0u);                                    // idRangeOffset[1]

    struct Tbl {
        const char *tag;
        std::vector<std::uint8_t> data;
    };
    std::vector<Tbl> tables{
        {"cmap", std::move(cmap)}, {"glyf", std::move(glyf)}, {"head", std::move(head)},
        {"hhea", std::move(hhea)}, {"hmtx", std::move(hmtx)}, {"loca", std::move(loca)},
        {"maxp", std::move(maxp)},
    };

    std::vector<std::uint8_t> ttf;
    put32(ttf, 0x00010000u);
    put16(ttf, std::uint16_t(tables.size()));
    put16(ttf, 64u);
    put16(ttf, 2u);
    put16(ttf, 48u);

    std::uint32_t offset = std::uint32_t(12 + tables.size() * 16);
    for (const auto &t : tables) {
        for (int i = 0; i < 4; ++i)
            ttf.push_back(std::uint8_t(t.tag[i]));
        put32(ttf, 0u);
        put32(ttf, offset);
        put32(ttf, std::uint32_t(t.data.size()));
        offset += std::uint32_t((t.data.size() + 3) & ~std::size_t(3));
    }
    for (const auto &t : tables) {
        ttf.insert(ttf.end(), t.data.begin(), t.data.end());
        while (ttf.size() % 4 != 0)
            ttf.push_back(0u);
    }
    return ttf;
}

void uiV2AutonomyAndJsonTests() {
    // 1. FontLoader + FontAsset baking, metrics, wrapText, and corrupt-input rejection
    {
        auto ttfBytes = makeMinimalValidTtf();
        auto res = FontLoader::loadMemory(ttfBytes, 24.f);
        check(bool(res) && res.value && res.value->valid(),
              "FontLoader::loadMemory bakes valid minimal TTF into R8 atlas");
        check(res.value->measureWidth("AAA", 1.f) > 10.f &&
                  res.value->measureHeight(1.f) >= 24.f,
              "FontAsset reports positive glyph width and line height");
        const auto *gA = res.value->glyph('A');
        check(gA && gA->width > 0.f && gA->height > 0.f,
              "FontAsset baked non-empty glyph bitmap for 'A'");

        std::array<std::uint8_t, 12> garbage{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        check(!FontLoader::loadMemory(garbage, 20.f), "FontLoader rejects corrupt bytes cleanly");
        check(!FontLoader::loadMemory({}, 20.f), "FontLoader rejects empty buffer cleanly");

        auto wrapped = HudCanvas::wrapText("Hello world from SOS UI v2", 90.f, 1.5f);
        check(wrapped.size() >= 3, "HudCanvas::wrapText wraps long strings into multiple lines");
    }

    // 2. HudCanvas UI v2 primitives + Z-ordered overlayLayers (layer 0 preserved)
    {
        HudCanvas c;
        auto tex = std::make_shared<TextureImage>();
        tex->width = 32;
        tex->height = 32;
        tex->topDown = true;
        tex->pixels.assign(32u * 32u * 4u, 255u);
        c.image(10, 10, 64, 64, tex);
        c.nineSlice(80, 10, 100, 50, tex, 8, 8, 8, 8);
        c.circle(200, 40, 20, {1, 0, 0});
        c.radialArc(260, 40, 24, 16, 0.f, 3.14f, {0, 1, 0});
        c.gradientRect(10, 90, 120, 40, {1, 0, 0}, 1.f, {0, 0, 1}, 1.f, true, 6.f);
        c.shadowRect(10, 90, 120, 40, 6.f, 10.f, 0.4f);
        check(c.items.size() == 1 + 9 + 4, "HudCanvas emitted image, 9-slice, and SDF primitives");
        c.pushLayer(100);
        c.roundedRect(0, 0, 50, 50, {1, 1, 1}, 1.f);
        c.popLayer();
        check(c.items.size() == 14 && c.overlayLayers[100].size() == 1,
              "HudCanvas keeps layer 0 in items and routes overlay layers separately");
    }

    // 3. CameraRig::worldToScreen matches inverse of screenToWorldRay
    {
        CameraRig rig;
        rig.camera.position = {0, 2, 5};
        rig.camera.yaw = 0;
        rig.camera.pitch = 0;
        auto sp = rig.worldToScreen({0, 2, -5}, 800, 600);
        check(sp.inFront && sp.visible && std::abs(sp.x - 400.f) < 1.f &&
                  std::abs(sp.y - 300.f) < 1.f,
              "CameraRig::worldToScreen projects center point to screen center");
        auto behind = rig.worldToScreen({0, 2, 15}, 800, 600);
        check(!behind.inFront && !behind.visible,
              "CameraRig::worldToScreen marks points behind camera invisible");
        auto offLeft = rig.worldToScreen({-50, 2, -5}, 800, 600);
        check(offLeft.inFront && !offLeft.visible && offLeft.x < 0.f,
              "CameraRig::worldToScreen marks in-front off-screen point as inFront && !visible");
    }

    // 4. UiContext anchors, Passive panels, HStack/Grid/ScrollArea, interact(), modal, dropdown, textInput
    {
        UiContext ui;
        HudCanvas c;
        UiInput in;
        in.windowWidth = 1000.f;
        in.windowHeight = 600.f;
        ui.beginFrame(c, in);

        auto rTL = ui.anchoredRect(UiAnchor::TopLeft, 200, 100, 16, 12);
        check(rTL.x == 16.f && rTL.y == 12.f, "TopLeft anchor uses exact offset");
        auto rBR = ui.anchoredRect(UiAnchor::BottomRight, 200, 100, 16, 12);
        check(rBR.x == 784.f && rBR.y == 488.f, "BottomRight anchor moves inward");
        auto rStr = ui.anchoredRect(UiAnchor::Stretch, 0, 0, 20, 10);
        check(rStr.x == 20.f && rStr.y == 10.f && rStr.w == 960.f && rStr.h == 580.f,
              "Stretch anchor insets all edges symmetrically");

        // Passive HUD panel does NOT capture mouse over empty panel space
        in.mouseX = 50.f;
        in.mouseY = 50.f;
        ui.beginFrame(c, in);
        if (ui.beginAnchoredPanel("hud", UiAnchor::TopLeft, 200, 100, 16, 16, "",
                                  UiPanelMode::Passive)) {
            ui.label("SCORE 100");
            ui.endPanel();
        }
        ui.endFrame();
        check(!ui.wantCaptureMouse(), "Passive HUD panel does not block world clicks");

        // Custom widget via allocateRect + interact (hover, right-click, tooltip)
        c = {};
        in.mouseX = 40.f;
        in.mouseY = 40.f;
        in.mouseRightPressed = true;
        in.mouseRightDown = true;
        ui.beginFrame(c, in);
        UiRect customR = ui.allocateRect(100.f, 60.f);
        auto st1 = ui.interact("custom_slot", customR);
        ui.tooltip("Custom tooltip");
        ui.endFrame();
        check(st1.hovered && !c.overlayLayers[200].empty(),
              "Custom interact() supports hover & layer-200 tooltip");

        c = {};
        in.mouseRightPressed = false;
        in.mouseRightDown = false;
        in.mouseRightReleased = true;
        ui.beginFrame(c, in);
        auto st2 = ui.interact("custom_slot", customR);
        ui.endFrame();
        check(st2.rightClicked, "Custom interact() detects right-click cleanly");

        // textInput: click to focus, type text, backspace, Enter commit, wantCaptureKeyboard
        std::string name = "Hi";
        c = {};
        in = {};
        in.windowWidth = 800.f;
        in.windowHeight = 600.f;
        in.mouseX = 180.f;
        in.mouseY = 44.f;
        in.mousePressed = true;
        in.mouseDown = true;
        ui.beginFrame(c, in);
        if (ui.beginPanel("p", 16, 16, 320, 200)) {
            ui.textInput("name_in", "Name", name, 16, "Enter name");
            ui.endPanel();
        }
        ui.endFrame();
        check(ui.wantCaptureKeyboard() && ui.wantsEscape(),
              "Focused textInput captures keyboard and Escape");

        c = {};
        in = {};
        in.windowWidth = 800.f;
        in.windowHeight = 600.f;
        in.textEntered = "!!";
        ui.beginFrame(c, in);
        bool edited = false;
        if (ui.beginPanel("p", 16, 16, 320, 200)) {
            edited = ui.textInput("name_in", "Name", name, 16);
            ui.endPanel();
        }
        ui.endFrame();
        check(edited && name == "Hi!!", "textInput appends typed ASCII characters");

        c = {};
        in.textEntered.clear();
        in.keyBackspace = true;
        ui.beginFrame(c, in);
        if (ui.beginPanel("p", 16, 16, 320, 200)) {
            ui.textInput("name_in", "Name", name, 16);
            ui.endPanel();
        }
        ui.endFrame();
        check(name == "Hi!", "textInput handles Backspace");

        c = {};
        in.keyBackspace = false;
        in.keyEnter = true;
        ui.beginFrame(c, in);
        if (ui.beginPanel("p", 16, 16, 320, 200)) {
            ui.textInput("name_in", "Name", name, 16);
            ui.endPanel();
        }
        ui.endFrame();
        check(ui.isTextInputCommitted() && !ui.wantCaptureKeyboard(),
              "textInput Enter commits and releases keyboard focus");

        // Modal closes on Escape & blocks clicks behind it
        bool modalOpen = true;
        c = {};
        in = {};
        in.windowWidth = 800.f;
        in.windowHeight = 600.f;
        ui.beginFrame(c, in);
        if (ui.beginModal("m", 300, 160, "PAUSE", &modalOpen)) {
            ui.label("Paused");
            ui.endModal();
        }
        ui.endFrame();
        check(modalOpen && ui.hasActiveModal() && ui.wantsEscape() && !c.overlayLayers[100].empty(),
              "beginModal emits on layer 100 and captures Escape");

        c = {};
        in.keyEscape = true;
        ui.beginFrame(c, in);
        if (ui.beginModal("m", 300, 160, "PAUSE", &modalOpen))
            ui.endModal();
        ui.endFrame();
        check(!modalOpen, "beginModal closes cleanly on Escape");

        // Toast queue update & layer-150 draw
        UiToastQueue toasts;
        toasts.push("Item collected!", 1.5f);
        c = {};
        in = {};
        ui.beginFrame(c, in);
        toasts.draw(ui);
        ui.endFrame();
        check(!c.overlayLayers[150].empty(), "UiToastQueue draws on layer 150");
        toasts.update(2.0f);
        check(toasts.size() == 0, "UiToastQueue expires finished notifications");
    }

    // 5. UiDocument JSON parse/serialize, bindings, custom slots, security rejection, reloadIfModified
    {
        const std::string sampleJson = R"({
            "version": 1,
            "theme": "darkGlass",
            "fonts": { "heading": { "path": "fonts/title.ttf", "size": 24 } },
            "textures": { "icon": "icons/coin.png" },
            "nodes": [
                {
                    "type": "panel",
                    "id": "hud_root",
                    "anchor": "topLeft",
                    "mode": "passive",
                    "w": 320, "h": 220,
                    "offsetX": 16, "offsetY": 16,
                    "title": "STATUS",
                    "children": [
                        { "type": "label", "id": "title_lbl", "bindText": "playerTitle", "text": "Fallback" },
                        { "type": "progressBar", "id": "hp_bar", "label": "HP", "bindFloat": "hp", "color": [0.9, 0.25, 0.2] },
                        { "type": "hstack", "id": "row", "h": 30, "equalWidth": true, "children": [
                            { "type": "button", "id": "play_btn", "label": "PLAY", "highlighted": true },
                            { "type": "checkbox", "id": "mute_chk", "label": "MUTE", "bindBool": "muted" }
                        ]},
                        { "type": "custom", "id": "minimap_slot", "w": 280, "h": 70 }
                    ]
                }
            ]
        })";

        auto parsed = UiDocument::parse(sampleJson);
        check(bool(parsed) && parsed.document->nodeCount() == 7,
              "UiDocument parses full hybrid layout with empty baseDir cleanly");

        // Round-trip serialize -> re-parse
        std::string serialized = parsed.document->serialize();
        auto reparsed = UiDocument::parse(serialized);
        check(bool(reparsed) && reparsed.document->nodeCount() == parsed.document->nodeCount(),
              "UiDocument serialize -> parse round-trip preserves structure");

        // Live bindings + custom slot callback execution
        float hp = 0.65f;
        bool muted = false;
        bool customCalled = false;
        UiRect capturedSlot{};
        UiBindings bindings;
        bindings.bindText("playerTitle", [] { return std::string("HERO"); });
        bindings.bindFloat("hp", &hp);
        bindings.bindBool("muted", &muted);
        bindings.bindCustom("minimap_slot", [&](UiContext &u, UiRect r) {
            customCalled = true;
            capturedSlot = r;
            u.canvas().rect(r.x, r.y, r.w, r.h, {0.1, 0.3, 0.2}, 0.8f);
        });

        UiContext ui;
        HudCanvas c;
        UiInput in;
        in.windowWidth = 1280.f;
        in.windowHeight = 720.f;
        ui.beginFrame(c, in);
        reparsed.document->draw(ui, bindings);
        ui.endFrame();
        check(customCalled && capturedSlot.w == 280.f && capturedSlot.h == 70.f &&
                  c.items.size() > 8,
              "UiDocument drives UiContext, bindings, and custom C++ widget slot");

        // Security: reject traversal and absolute asset paths!
        check(!UiDocument::parse(R"({"textures":{"bad":"../secret.png"},"nodes":[]})"),
              "UiDocument hard-fails on '..' path traversal");
        check(!UiDocument::parse(R"({"fonts":{"bad":{"path":"/etc/passwd","size":16}},"nodes":[]})"),
              "UiDocument hard-fails on absolute font path");
        check(!UiDocument::parse(R"({"textures":{"bad":"C:/Windows/win.ini"},"nodes":[]})"),
              "UiDocument hard-fails on Windows drive-letter path");
        check(!UiDocument::parse("{ invalid json"), "UiDocument rejects malformed JSON cleanly");

        // Atomic reloadIfModified keeps last-good document if edited file has syntax error
        auto tmpPath = std::filesystem::temp_directory_path() / "sos_ui_v2_reload_test.ui.json";
        check(reparsed.document->saveFile(tmpPath), "UiDocument::saveFile writes JSON");
        auto fromDisk = UiDocument::loadFile(tmpPath);
        check(bool(fromDisk) && fromDisk.document->nodeCount() == 7,
              "UiDocument::loadFile reads saved JSON");
        {
            std::ofstream broken(tmpPath, std::ios::binary | std::ios::trunc);
            broken << "{ broken";
        }
        std::error_code ec;
        std::filesystem::last_write_time(
            tmpPath, std::filesystem::last_write_time(tmpPath, ec) + std::chrono::seconds(2), ec);
        check(!fromDisk.document->reloadIfModified() && fromDisk.document->nodeCount() == 7,
              "UiDocument::reloadIfModified preserves last-good document on syntax error");
        std::filesystem::remove(tmpPath, ec);
    }
}
void phase1EnTTAndJsonTests() {
    Blank sc;
    auto p = sc.spawnWithId(42, "Parent", {1, 2, 3});
    auto c = sc.spawnWithId(77, "Child", {4, 0, 0});
    c.setParent(42);
    c.emplace<GltfModelComponent>(GltfModelComponent{"Assets/Hero.glb", 1, true, true, 1.25f, 0.f});
    c.emplace<CameraComponent>(CameraComponent{true, 70.f, 0.1f, 300.f});
    p.emplace<SkyboxComponent>(SkyboxComponent{"Assets/Sky.hdr", 1.5f, 45.f});

    sc.updateWorldTransforms();
    check(c.worldVersion() > 0 && c.has<GltfModelComponent>() && c.has<CameraComponent>(),
          "Phase 1 EnTT components & worldVersion updated");

    // Cycle rejection
    bool threw = false;
    try {
        p.setParent(77);
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    check(threw, "Phase 1 EnTT hierarchy cycle rejected");

    // nlohmann/json v2 scene serialize + BOM-safe file load
    std::string serialized = SceneSerializer::serialize(sc);
    check(serialized.find("\"version\": 2") != std::string::npos,
          "Phase 1 SceneSerializer emits version 2");

    auto tmpBom = std::filesystem::temp_directory_path() / "sos_v2_bom_test.sos.json";
    {
        std::ofstream out(tmpBom, std::ios::binary | std::ios::trunc);
        out << "\xEF\xBB\xBF" << serialized;
    }
    Blank reloaded;
    SceneSerializeOptions opt;
    opt.preserveIds = true;
    auto loadRes = SceneSerializer::loadFile(AssetPaths::pathToUtf8(tmpBom), reloaded, true, opt);
    std::error_code ec;
    std::filesystem::remove(tmpBom, ec);
    check(loadRes.ok && reloaded.find(42).valid() && reloaded.find(77).valid() &&
              reloaded.find(77).parentId() == 42,
          "Phase 1 BOM-safe JSON load & UUID preservation");
}

void waveA1SerializationAndSecurityTests() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path baseTmp = fs::temp_directory_path() / "sos_wave_a1_dev8_tests";
    fs::remove_all(baseTmp, ec);
    const fs::path assetRoot = baseTmp / "Project";
    const fs::path outsideDir = baseTmp / "Outside";
    fs::create_directories(assetRoot / "Scenes", ec);
    fs::create_directories(assetRoot / "Terrain", ec);
    fs::create_directories(assetRoot / "Prefabs", ec);
    fs::create_directories(assetRoot / "Assets", ec);
    fs::create_directories(outsideDir, ec);
    const std::string assetRootStr = AssetPaths::pathToUtf8(assetRoot);

    // 1. B03: const serialize* must perform ZERO disk writes, while saveFile/savePrefabFile DO write terrain binary
    {
        Blank sc;
        auto terrEnt = sc.spawn("MainTerrain");
        TerrainComponent tc;
        tc.terrainPath = "Terrain/main.sosterrain";
        tc.asset = TerrainAsset::createFlat(64, 1.f);
        tc.asset->setHeightAt(10, 10, 5.5f);
        terrEnt.emplace<TerrainComponent>(std::move(tc));

        const fs::path terrainBin = assetRoot / "Terrain" / "main.sosterrain";
        (void)SceneSerializer::serialize(sc, assetRootStr);
        (void)SceneSerializer::serializeEntity(terrEnt, assetRootStr);
        (void)SceneSerializer::serializeEntitySubtree(sc, terrEnt.uuid(), assetRootStr);
        check(!fs::exists(terrainBin),
              "B03: serialize(), serializeEntity(), and serializeEntitySubtree() do NOT write .sosterrain to disk");

        const fs::path sceneFile = assetRoot / "Scenes" / "Main.sos.json";
        check(SceneSerializer::saveFile(AssetPaths::pathToUtf8(sceneFile), sc, assetRootStr),
              "saveFile succeeds and writes scene + terrain binary");
        check(fs::exists(terrainBin), "saveFile writes .sosterrain binary inside assetRoot");
        check(!fs::exists(fs::path(sceneFile.string() + ".tmp")),
              "Atomic saveFile leaves no .tmp file behind");

        Blank reloaded;
        SceneSerializeOptions opt;
        opt.assetRoot = assetRootStr;
        auto lr = SceneSerializer::loadFile(AssetPaths::pathToUtf8(sceneFile), reloaded, true, opt);
        check(lr.ok, "loadFile reloads saved scene cleanly");
        Entity rTerr = reloaded.findByName("MainTerrain");
        check(rTerr && rTerr.has<TerrainComponent>() &&
                  std::abs(rTerr.get<TerrainComponent>().asset->heightAt(10, 10) - 5.5f) < 1e-4f,
              "Terrain heightfield round-trips via saveFile/loadFile");

        // savePrefabFile also writes terrain binary via resolveWithin
        terrEnt.get<TerrainComponent>().terrainPath = "Terrain/prefab_terr.sosterrain";
        const fs::path prefabTerrain = assetRoot / "Terrain" / "prefab_terr.sosterrain";
        const fs::path prefabFile = assetRoot / "Prefabs" / "Island.sosprefab.json";
        check(SceneSerializer::savePrefabFile(AssetPaths::pathToUtf8(prefabFile), sc,
                                              terrEnt.uuid(), assetRootStr),
              "savePrefabFile saves terrain prefab");
        check(fs::exists(prefabTerrain), "savePrefabFile writes .sosterrain binary inside assetRoot");
    }

    // 2. Path-traversal rejection when assetRoot is set
    {
        auto evilTerrain = TerrainAsset::createFlat(64, 1.f);
        evilTerrain->setHeightAt(3, 3, 99.0f);
        const fs::path outsideTerr = outsideDir / "evil.sosterrain";
        check(evilTerrain->saveBinary(AssetPaths::pathToUtf8(outsideTerr)), "Create outside terrain");

        auto tga = makeTestTga2x2({{{{255, 0, 0, 255}}, {{0, 255, 0, 255}},
                                    {{0, 0, 255, 255}}, {{255, 255, 255, 255}}}});
        const fs::path outsideTex = outsideDir / "evil.tga";
        {
            std::ofstream out(outsideTex, std::ios::binary);
            out.write(reinterpret_cast<const char *>(tga.data()), std::streamsize(tga.size()));
        }

        const std::string traversalJson = R"({
            "version": 2,
            "lighting": { "hdriPath": "../Outside/evil.hdr" },
            "entities": [
                {
                    "id": 1,
                    "name": "Evil",
                    "transform": { "position": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
                    "mesh": {
                        "source": "asset:../Outside/evil.obj#0",
                        "material": {
                            "albedoPath": "../Outside/evil.tga",
                            "sourcePath": "/etc/passwd"
                        }
                    },
                    "audioSource": { "clipPath": "../Outside/evil.wav" },
                    "gltfModel": { "path": "/etc/passwd" },
                    "terrain": { "terrainPath": "../Outside/evil.sosterrain", "width": 64, "height": 64 }
                }
            ]
        })";

        Blank sc;
        SceneSerializeOptions opt;
        opt.assetRoot = assetRootStr;
        auto res = SceneSerializer::deserialize(traversalJson, sc, true, opt);
        check(res.ok, "Traversal scene deserializes safely while rejecting unsafe asset paths");
        check(sc.lighting.hdriPath.empty(), "Traversal hdriPath rejected when assetRoot is set");
        Entity evil = sc.findByName("Evil");
        check(evil.valid(), "Entity created");
        const auto &mc = evil.get<MeshComponent>();
        check(!mc.asset && (!mc.material || (!mc.material->customAlbedo && mc.material->sourcePath.empty())),
              "Traversal mesh source, albedoPath, and material sourcePath rejected");
        check(evil.get<AudioSourceComponent>().clipPath.empty(),
              "Traversal audioSource clipPath rejected");
        check(evil.get<GltfModelComponent>().path.empty(),
              "Absolute outside gltfModel path rejected");
        const auto &tc = evil.get<TerrainComponent>();
        check(tc.terrainPath.empty() && std::abs(tc.asset->heightAt(3, 3)) < 1e-5f,
              "Traversal terrainPath rejected and outside binary NOT loaded");
    }

    // 3. NaN/Inf floats & control chars produce valid parseable JSON, plus version validation
    {
        Blank sc;
        auto e = sc.spawn("Hero\x01\n\"\\");
        e.transform().position = {std::numeric_limits<float>::quiet_NaN(), 2.0f,
                                  std::numeric_limits<float>::infinity()};
        PointLightComponent pl;
        pl.intensity = std::numeric_limits<float>::infinity();
        pl.range = -std::numeric_limits<float>::infinity();
        e.emplace<PointLightComponent>(pl);

        std::string json = SceneSerializer::serialize(sc);
        bool parsedOk = false;
        try {
            auto parsed = nlohmann::json::parse(json);
            parsedOk = parsed.is_object();
        } catch (...) {
            parsedOk = false;
        }
        check(parsedOk, "nlohmann::json::parse accepts serialized NaN/Inf and control chars");

        Blank dst;
        auto res = SceneSerializer::deserialize(json, dst);
        check(res.ok && dst.entities().size() == 1, "Sanitized scene deserializes cleanly");
        Entity de = dst.entities().front();
        check(de.name() == "Hero\x01\n\"\\", "Control chars & quotes in entity name round-trip");
        check(std::isfinite(de.transform().position.x) && std::isfinite(de.transform().position.z) &&
                  std::isfinite(de.get<PointLightComponent>().intensity),
              "Non-finite floats sanitized cleanly");

        check(!SceneSerializer::deserialize(R"({"version": 99, "entities": []})", dst).ok,
              "Unsupported future scene version 99 rejected cleanly");
        check(!SceneSerializer::deserialize(R"({"version": 0, "entities": []})", dst).ok,
              "Invalid scene version 0 rejected cleanly");
        check(!SceneSerializer::deserialize(R"({"version": -1, "entities": []})", dst).ok,
              "Negative scene version rejected cleanly");
        check(SceneSerializer::deserialize(R"({"version": 1, "entities": []})", dst).ok,
              "Legacy scene version 1 still accepted for backwards compatibility");
    }

    // 4. B11 (128x128 default) & Full V2 Component Parity
    {
        Blank dst;
        auto tRes = SceneSerializer::deserialize(
            R"({"version": 2, "entities": [{"name": "DefTerrain", "terrain": {}}]})", dst);
        check(tRes.ok, "Default terrain JSON deserializes");
        Entity dt = dst.findByName("DefTerrain");
        check(dt && dt.has<TerrainComponent>() &&
                  dt.get<TerrainComponent>().asset->width == 128 &&
                  dt.get<TerrainComponent>().asset->height == 128,
              "B11: Fallback terrain dimensions are 128x128 (even for Jolt)");

        // PointLightComponent default cone cosines and castsShadow
        auto lRes = SceneSerializer::deserialize(
            R"({"version": 2, "entities": [{"name": "Lamp", "pointLight": {"color": [1, 0.5, 0.25], "castsShadow": true}}]})",
            dst);
        check(lRes.ok, "Lamp JSON deserializes");
        Entity dl = dst.findByName("Lamp");
        check(dl && dl.has<PointLightComponent>() && dl.get<PointLightComponent>().castsShadow &&
                  !dl.get<PointLightComponent>().isSpot() &&
                  dl.get<PointLightComponent>().innerConeCos == -1.f &&
                  dl.get<PointLightComponent>().outerConeCos == -1.f,
              "PointLightComponent preserves castsShadow and default -1 cone cosines");

        // Inactive entity + NavAgent + InstancedMesh + AudioSource(Linear/fades) + GltfModel + CharCtrl
        Blank src;
        src.lighting.hdriPath = "Assets/Sky.hdr";

        auto inactiveEnt = src.spawn("HiddenEnemy", {1, 2, 3});
        inactiveEnt.get<TagComponent>().active = false;

        auto actor = src.spawn("Actor", {4, 5, 6});
        NavAgentComponent nav;
        nav.radius = 0.8f;
        nav.height = 2.4f;
        nav.maxSpeed = 7.5f;
        nav.maxAcceleration = 12.f;
        nav.setDestination({10.f, 2.f, -5.f});
        actor.emplace<NavAgentComponent>(nav);

        AudioSourceComponent aud;
        aud.clipPath = "Assets/footstep.wav";
        aud.attenuation = AttenuationModel::Linear;
        aud.fadeInSec = 0.25f;
        aud.stopFadeSec = 0.75f;
        actor.emplace<AudioSourceComponent>(aud);

        InstancedMeshComponent im;
        im.asset = PrimitiveFactory::createCylinder();
        im.material = MaterialAsset::grass();
        im.visible = false;
        im.castsShadow = false;
        im.doubleSided = true;
        im.maxDrawDistance = 150.f;
        im.shadowMaxDistance = 80.f;
        im.add({1, 0, 2}, {1.5f, 2.f, 1.5f}, {0.1f, 0.2f, 0.3f}, {0.8f, 0.9f, 0.7f}, 0.5f);
        im.add({-3, 1, 4}, {1.f, 1.f, 1.f}, {0.f, 1.5f, 0.f}, {1.f, 0.5f, 0.5f}, 1.2f);
        actor.emplace<InstancedMeshComponent>(std::move(im));

        CharacterControllerComponent cc;
        cc.walkSpeed = 9.5f;
        cc.jumpSpeed = 11.0f;
        actor.emplace<CharacterControllerComponent>(cc);

        actor.emplace<GltfModelComponent>(GltfModelComponent{"", 2, false, false, 1.5f, 0.f});

        std::string parityJson = SceneSerializer::serialize(src, assetRootStr);
        Blank parityDst;
        SceneSerializeOptions pOpt;
        pOpt.assetRoot = assetRootStr;
        auto pRes = SceneSerializer::deserialize(parityJson, parityDst, true, pOpt);
        check(pRes.ok && pRes.entitiesLoaded == 2,
              "Inactive entity + active entity both serialized and reloaded");

        bool foundInactive = false;
        for (const auto &ent : parityDst.entities()) {
            if (ent.name() == "HiddenEnemy") {
                foundInactive = true;
                check(!ent.get<TagComponent>().active && !ent.active(),
                      "TagComponent::active == false preserved across serialize/deserialize");
            }
        }
        check(foundInactive, "Inactive entity was not dropped during serialize()");

        Entity dActor = parityDst.findByName("Actor");
        check(dActor.valid(), "Active actor restored");
        const auto &dNav = dActor.get<NavAgentComponent>();
        check(std::abs(dNav.radius - 0.8f) < 1e-4f && std::abs(dNav.height - 2.4f) < 1e-4f &&
                  std::abs(dNav.maxSpeed - 7.5f) < 1e-4f &&
                  std::abs(dNav.maxAcceleration - 12.f) < 1e-4f && dNav.hasTarget &&
                  length(dNav.target - Vec3{10.f, 2.f, -5.f}) < 1e-4f,
              "NavAgentComponent round-trips completely");

        const auto &dAud = dActor.get<AudioSourceComponent>();
        check(dAud.attenuation == AttenuationModel::Linear &&
                  std::abs(dAud.fadeInSec - 0.25f) < 1e-4f &&
                  std::abs(dAud.stopFadeSec - 0.75f) < 1e-4f,
              "AudioSourceComponent AttenuationModel::Linear, fadeInSec, stopFadeSec round-trip");

        const auto &dIm = dActor.get<InstancedMeshComponent>();
        check(dIm.asset == PrimitiveFactory::createCylinder() && dIm.material &&
                  !dIm.visible && !dIm.castsShadow && dIm.doubleSided &&
                  std::abs(dIm.maxDrawDistance - 150.f) < 1e-4f &&
                  std::abs(dIm.shadowMaxDistance - 80.f) < 1e-4f &&
                  dIm.instances.size() == 2 &&
                  length(dIm.instances[0].position - Vec3{1, 0, 2}) < 1e-4f &&
                  length(dIm.instances[1].tint - Vec3{1.f, 0.5f, 0.5f}) < 1e-4f &&
                  std::abs(dIm.instances[1].emission - 1.2f) < 1e-4f,
              "InstancedMeshComponent round-trips completely");

        const auto &dCc = dActor.get<CharacterControllerComponent>();
        check(std::abs(dCc.walkSpeed - 9.5f) < 1e-4f && std::abs(dCc.jumpSpeed - 11.0f) < 1e-4f,
              "CharacterControllerComponent round-trips");

        const auto &dGm = dActor.get<GltfModelComponent>();
        check(dGm.path.empty() && dGm.activeClip == 2 && !dGm.playing && !dGm.loop &&
                  std::abs(dGm.speed - 1.5f) < 1e-4f,
              "GltfModelComponent preserves empty path without turning into assetRoot");

        check(!parityDst.lighting.hdriPath.empty() &&
                  parityDst.lighting.hdriPath.find("Assets/Sky.hdr") != std::string::npos,
              "SceneLighting::hdriPath round-trips cleanly");
    }

    // 5. DataDrivenScene loadGameManifest & DataDrivenScene::build() security/error handling
    {
        const fs::path badManifest = baseTmp / "bad_game.sos.json";
        {
            std::ofstream out(badManifest, std::ios::binary | std::ios::trunc);
            out << R"({"width": "not_a_number", "title": 42, "scenes": [{"name": 123, "path": "a"}]})";
        }
        auto mRes = loadGameManifest(badManifest);
        check(!mRes.ok && !mRes.error.empty(),
              "loadGameManifest catches nlohmann::json::type_error cleanly");

        DataDrivenScene missingScene("Scenes/Missing.sos.json", assetRootStr);
        missingScene.build();
        check(!missingScene.isLoaded() && !missingScene.lastError().empty(),
              "DataDrivenScene::build() records error cleanly on missing scene");

        DataDrivenScene travScene("../Outside/evil.sos.json", assetRootStr);
        travScene.build();
        check(!travScene.isLoaded() && !travScene.lastError().empty(),
              "DataDrivenScene::build() rejects traversal scenePath outside assetRoot");
    }

    // 6. Symlink escape, saveFile terrain traversal refusal, string AttenuationModel & Camera/Skybox parity
    {
        // Symlink inside assetRoot pointing outside
        const fs::path symTerr = assetRoot / "Terrain" / "symlink_escape.sosterrain";
        std::error_code symEc;
        fs::create_symlink(outsideDir / "evil.sosterrain", symTerr, symEc);
        if (!symEc) {
            Blank symScene;
            SceneSerializeOptions sOpt;
            sOpt.assetRoot = assetRootStr;
            auto sRes = SceneSerializer::deserialize(
                R"({"version": 2, "entities": [{"name": "SymT", "terrain": {"terrainPath": "Terrain/symlink_escape.sosterrain", "width": 64, "height": 64}}]})",
                symScene, true, sOpt);
            check(sRes.ok, "Symlink test scene deserializes");
            Entity st = symScene.findByName("SymT");
            check(st && st.get<TerrainComponent>().terrainPath.empty() &&
                      std::abs(st.get<TerrainComponent>().asset->heightAt(3, 3)) < 1e-5f,
                  "Symlink escape outside assetRoot rejected");
        }

        // saveFile refuses writing terrain binary outside assetRoot
        Blank escSc;
        auto escEnt = escSc.spawn("EscTerr");
        TerrainComponent escTc;
        escTc.terrainPath = "../Outside/escaped.sosterrain";
        escTc.asset = TerrainAsset::createFlat(64, 1.f);
        escEnt.emplace<TerrainComponent>(std::move(escTc));
        check(!SceneSerializer::saveFile(AssetPaths::pathToUtf8(assetRoot / "Scenes" / "Esc.sos.json"),
                                         escSc, assetRootStr),
              "saveFile refuses terrainPath traversing outside assetRoot");
        check(!fs::exists(outsideDir / "escaped.sosterrain"),
              "Refused terrain binary was NOT written outside assetRoot");

        // String AttenuationModel + CameraComponent + SkyboxComponent
        Blank strSc;
        SceneSerializeOptions sOpt;
        sOpt.assetRoot = assetRootStr;
        auto sr = SceneSerializer::deserialize(
            R"({"version": 2, "entities": [
                {"name": "StrAudio", "audioSource": {"attenuation": "Linear"}},
                {"name": "Cam", "cameraComponent": {"primary": true, "fovDeg": 75.0, "nearPlane": 0.2, "farPlane": 900.0}},
                {"name": "Sky", "skybox": {"hdriPath": "Assets/Sky.hdr", "intensity": 1.8, "rotationDeg": 90.0}}
            ]})",
            strSc, true, sOpt);
        check(sr.ok, "String attenuation & Camera/Skybox JSON deserializes");
        check(strSc.findByName("StrAudio").get<AudioSourceComponent>().attenuation ==
                  AttenuationModel::Linear,
              "AudioSourceComponent parses string attenuation 'Linear'");
        const auto &camC = strSc.findByName("Cam").get<CameraComponent>();
        check(camC.primary && std::abs(camC.fovDeg - 75.f) < 1e-4f &&
                  std::abs(camC.farPlane - 900.f) < 1e-4f,
              "CameraComponent deserializes");
        const auto &skyC = strSc.findByName("Sky").get<SkyboxComponent>();
        check(skyC.hdriPath.find("Assets/Sky.hdr") != std::string::npos &&
                  std::abs(skyC.intensity - 1.8f) < 1e-4f,
              "SkyboxComponent deserializes");
        std::string rtJson = SceneSerializer::serialize(strSc, assetRootStr);
        Blank rtSc;
        check(SceneSerializer::deserialize(rtJson, rtSc, true, sOpt).ok,
              "CameraComponent & SkyboxComponent round-trip cleanly");
        check(rtSc.findByName("Cam").has<CameraComponent>() &&
                  rtSc.findByName("Sky").has<SkyboxComponent>() &&
                  std::abs(rtSc.findByName("Sky").get<SkyboxComponent>().rotationDeg - 90.f) < 1e-4f,
              "CameraComponent & SkyboxComponent fields preserved across round-trip");
    }

    fs::remove_all(baseTmp, ec);
}

void waveB1bScriptingAndInputTests() {
    // 1. SOS_REGISTER_BEHAVIOR for namespaced classes, WITH_DEFAULTS, and built-in defaultProperties
    {
        auto &reg = BehaviorRegistry::global();
        check(reg.has("TestNsBehavior"), "SOS_REGISTER_BEHAVIOR registers namespaced class");
        auto nsBeh = reg.create("TestNsBehavior", {{"speed", "3.5"}});
        auto *nsTyped = dynamic_cast<test_ns::SampleNamespacedBehavior *>(nsBeh.get());
        check(nsTyped != nullptr && std::abs(nsTyped->speed - 3.5f) < 1e-4f,
              "Namespaced registered behavior receives PropertyMap cleanly");

        check(reg.has("TestDefaultedBehavior"),
              "SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS registers namespaced class");
        auto defProps = reg.defaultProperties("TestDefaultedBehavior");
        check(defProps.size() == 2 && defProps["power"] == "42" && defProps["label"] == "hero",
              "defaultProperties returns registered metadata");

        auto checkHasKeys = [&](std::string_view id, std::initializer_list<const char *> keys) {
            auto p = reg.defaultProperties(id);
            for (const char *k : keys)
                check(p.find(k) != p.end(), "Built-in behavior defaultProperties includes expected key");
        };
        checkHasKeys("Spinner", {"speedX", "speedY", "speedZ"});
        checkHasKeys("Floater", {"amplitude", "frequency"});
        checkHasKeys("ThirdPersonMover", {"moveSpeed", "jumpSpeed"});
        checkHasKeys("CharacterMover", {"moveSpeed", "jumpSpeed"});
        checkHasKeys("PatrolAgent", {"waypoint"});
    }

    // 2. BehaviorRegistry::attachToEntity duplicate ScriptBehavior fix when behaviorId == ""
    {
        Blank sc;
        ScriptRule rotRule;
        rotRule.trigger = ScriptTrigger::OnUpdate;
        rotRule.action = ScriptAction::Rotate;
        rotRule.vecParam = {0.f, 1.f, 0.f};

        auto e1 = sc.spawn("EmptyIdDirect");
        auto &sc1 = e1.emplace<ScriptComponent>();
        sc1.behaviorId = "";
        sc1.rules.push_back(rotRule);
        check(BehaviorRegistry::global().attachToEntity(e1, sc1),
              "attachToEntity succeeds for empty behaviorId");
        check(e1.behaviorCount() == 1 && sc1.runtimeAttached,
              "Empty behaviorId attaches EXACTLY 1 ScriptBehavior (not 2) and marks runtimeAttached");

        auto e2 = sc.spawn("EmptyIdTick");
        auto &sc2 = e2.emplace<ScriptComponent>();
        sc2.behaviorId = "";
        sc2.rules.push_back(rotRule);
        for (int i = 0; i < 3; ++i)
            sc.tick(0.1, {});
        check(e2.behaviorCount() == 1 && e2.get<ScriptComponent>().runtimeAttached,
              "Scene::tick attaches exactly 1 ScriptBehavior for empty behaviorId");
        check(std::abs(e2.transform().rotation.y - 0.3f) < 1e-4f,
              "ScriptRule executes once per tick (no duplicate attachment doubling rotation)");

        auto e3 = sc.spawn("CustomPlusRules");
        auto &sc3 = e3.emplace<ScriptComponent>();
        sc3.behaviorId = "TestNsBehavior";
        sc3.rules.push_back(rotRule);
        check(BehaviorRegistry::global().attachToEntity(e3, sc3) && e3.behaviorCount() == 2,
              "Custom C++ behavior + non-empty rules still attaches both behaviors");
    }

    // 3. PropertyBag::getBool fallback & case-insensitive parsing
    {
        BehaviorRegistry::PropertyMap m{
            {"t1", "TRUE"}, {"t2", "1"}, {"t3", "Yes"}, {"t4", "on"},
            {"f1", "FALSE"}, {"f2", "0"}, {"f3", "No"}, {"f4", "OFF"},
            {"bad", "maybe"}, {"empty", ""},
        };
        PropertyBag bag{&m};
        check(bag.getBool("t1", false) && bag.getBool("t2", false) &&
                  bag.getBool("t3", false) && bag.getBool("t4", false),
              "PropertyBag::getBool parses true/1/yes/on case-insensitively");
        check(!bag.getBool("f1", true) && !bag.getBool("f2", true) &&
                  !bag.getBool("f3", true) && !bag.getBool("f4", true),
              "PropertyBag::getBool parses false/0/no/off case-insensitively");
        check(bag.getBool("bad", true) && !bag.getBool("bad", false),
              "PropertyBag::getBool returns fallback on unrecognized string 'maybe'");
        check(bag.getBool("empty", true) && !bag.getBool("empty", false) &&
                  bag.getBool("missing", true) && !bag.getBool("missing", false),
              "PropertyBag::getBool returns fallback on empty or missing key");
    }

    // 4. GameInput::keys, case-insensitive actionState, and ScriptBehavior::checkKeyPressed
    {
        GameInput gin;
        gin.keys[KeyCode::F] = {true, true, false};
        gin.keys[KeyCode::R] = {false, false, true};
        gin.actions["Interact"] = {true, true, false};
        check(gin.keyDown(KeyCode::F) && gin.keyPressed(KeyCode::F) && !gin.keyReleased(KeyCode::F),
              "GameInput::keyDown/keyPressed/keyReleased query GameInput::keys");
        check(!gin.keyDown(KeyCode::R) && !gin.keyPressed(KeyCode::R) && gin.keyReleased(KeyCode::R),
              "GameInput::keyReleased reports released state");
        check(!gin.keyDown(KeyCode::Q) && !gin.keyPressed(KeyCode::Q) && !gin.keyReleased(KeyCode::Q),
              "GameInput returns false for unpopulated keys");
        check(gin.actionPressed("Interact") && gin.actionPressed("interact") &&
                  gin.actionDown("INTERACT"),
              "GameInput::actionState supports case-insensitive action lookup");

        auto testRuleKey = [&](std::string_view ruleKey, auto setupInput) {
            Blank sc;
            auto ent = sc.spawn("KeyTarget");
            ScriptRule r;
            r.trigger = ScriptTrigger::OnKeyPressed;
            r.action = ScriptAction::Translate;
            r.keyName = std::string(ruleKey);
            r.vecParam = {1.f, 0.f, 0.f};
            ent.emplace<ScriptComponent>().rules.push_back(r);

            sc.tick(1. / 60., {}); // No key pressed -> should not move
            check(std::abs(ent.transform().position.x) < 1e-5f,
                  "OnKeyPressed does not fire when key is not pressed");

            GameInput frame{};
            setupInput(frame);
            sc.tick(1. / 60., frame);
            check(std::abs(ent.transform().position.x - 1.f) < 1e-5f,
                  "OnKeyPressed fires when matching key/action is pressed");
        };

        testRuleKey("F", [](GameInput &f) { f.keys[KeyCode::F] = {true, true, false}; });
        testRuleKey("Enter", [](GameInput &f) { f.keys[KeyCode::Enter] = {true, true, false}; });
        testRuleKey("Return", [](GameInput &f) { f.keys[KeyCode::Enter] = {true, true, false}; });
        testRuleKey("Escape", [](GameInput &f) { f.keys[KeyCode::Escape] = {true, true, false}; });
        testRuleKey("Esc", [](GameInput &f) { f.keys[KeyCode::Escape] = {true, true, false}; });
        testRuleKey("1", [](GameInput &f) { f.keys[KeyCode::Num1] = {true, true, false}; });
        testRuleKey("9", [](GameInput &f) { f.keys[KeyCode::Num9] = {true, true, false}; });
        testRuleKey("0", [](GameInput &f) { f.keys[KeyCode::Num0] = {true, true, false}; });
        testRuleKey("Q", [](GameInput &f) { f.keys[KeyCode::Q] = {true, true, false}; });
        testRuleKey("R", [](GameInput &f) { f.keys[KeyCode::R] = {true, true, false}; });
        testRuleKey("Shift", [](GameInput &f) { f.keys[KeyCode::LShift] = {true, true, false}; });
        testRuleKey("LeftShift", [](GameInput &f) { f.keys[KeyCode::LShift] = {true, true, false}; });
        testRuleKey("Tab", [](GameInput &f) { f.keys[KeyCode::Tab] = {true, true, false}; });
        testRuleKey("MouseRight", [](GameInput &f) { f.mouseRight = {true, true, false}; });
        testRuleKey("interact", [](GameInput &f) { f.actions["Interact"] = {true, true, false}; });
    }

    // 5. ScriptAction::SetVelocity on CharacterControllerComponent & RigidBodyComponent + SetVisible
    {
        Blank sc;
        auto ccEnt = sc.spawn("CharJumpPad");
        ccEnt.emplace<CharacterControllerComponent>();
        ScriptRule jumpRule;
        jumpRule.trigger = ScriptTrigger::OnStart;
        jumpRule.action = ScriptAction::SetVelocity;
        jumpRule.vecParam = {3.f, 9.5f, -2.f};
        ccEnt.emplace<ScriptComponent>().rules.push_back(jumpRule);

        auto ccHoriz = sc.spawn("CharHoriz");
        ccHoriz.emplace<CharacterControllerComponent>();
        ScriptRule horizRule;
        horizRule.trigger = ScriptTrigger::OnStart;
        horizRule.action = ScriptAction::SetVelocity;
        horizRule.vecParam = {4.f, 0.f, 1.f};
        ccHoriz.emplace<ScriptComponent>().rules.push_back(horizRule);

        auto rbEnt = sc.spawn("RbMover");
        rbEnt.emplace<RigidBodyComponent>();
        ScriptRule rbRule;
        rbRule.trigger = ScriptTrigger::OnStart;
        rbRule.action = ScriptAction::SetVelocity;
        rbRule.vecParam = {2.f, 5.f, -3.f};
        rbEnt.emplace<ScriptComponent>().rules.push_back(rbRule);

        auto visEnt = sc.spawn("VisToggle");
        visEnt.emplace<MeshComponent>().visible = true;
        visEnt.emplace<InstancedMeshComponent>().visible = true;
        ScriptRule visRule;
        visRule.trigger = ScriptTrigger::OnStart;
        visRule.action = ScriptAction::SetVisible;
        visRule.floatParam = 0.f;
        visEnt.emplace<ScriptComponent>().rules.push_back(visRule);

        sc.tick(0.0, {});

        const auto &cc1 = ccEnt.get<CharacterControllerComponent>();
        check(length(cc1.wishVelocity - Vec3{3.f, 9.5f, -2.f}) < 1e-4f &&
                  std::abs(cc1.velocity.y - 9.5f) < 1e-4f &&
                  std::abs(cc1.jumpSpeed - 9.5f) < 1e-4f && cc1.jumpRequested,
              "ScriptAction::SetVelocity drives CharacterControllerComponent and triggers upward jump");

        const auto &cc2 = ccHoriz.get<CharacterControllerComponent>();
        check(length(cc2.wishVelocity - Vec3{4.f, 0.f, 1.f}) < 1e-4f && !cc2.jumpRequested,
              "ScriptAction::SetVelocity with y==0 sets wishVelocity without forcing jump");

        const auto &rb = rbEnt.get<RigidBodyComponent>();
        check(length(rb.velocity - Vec3{2.f, 5.f, -3.f}) < 1e-4f,
              "ScriptAction::SetVelocity continues to drive RigidBodyComponent");

        check(!visEnt.get<MeshComponent>().visible && !visEnt.get<InstancedMeshComponent>().visible,
              "ScriptAction::SetVisible updates both MeshComponent and InstancedMeshComponent");
    }

    // 6. Behavior lifecycle hooks & ContactInfo 2-arg -> 1-arg backwards-compatible delegation
    {
        struct LegacyCol : Behavior {
            int enterCount = 0;
            int stayCount = 0;
            void onCollisionEnter(Entity *) override { ++enterCount; }
            void onCollisionStay(Entity *) override { ++stayCount; }
        };
        LegacyCol legacy;
        Behavior *bLegacy = &legacy;
        ContactInfo ci{{1.f, 2.f, 3.f}, {0.f, 1.f, 0.f}, 12.5f};
        bLegacy->onCollisionEnter(nullptr, ci);
        bLegacy->onCollisionStay(nullptr, ci);
        check(legacy.enterCount == 1 && legacy.stayCount == 1,
              "2-arg Behavior::onCollisionEnter/Stay delegate cleanly to legacy 1-arg overrides");

        struct ModernCol : Behavior {
            ContactInfo lastEnter{};
            ContactInfo lastStay{};
            int lateUpdates = 0, destroys = 0, enables = 0, disables = 0;
            void onLateUpdate(double) override { ++lateUpdates; }
            void onDestroy() override { ++destroys; }
            void onEnable() override { ++enables; }
            void onDisable() override { ++disables; }
            void onCollisionEnter(Entity *, const ContactInfo &info) override { lastEnter = info; }
            void onCollisionStay(Entity *, const ContactInfo &info) override { lastStay = info; }
        };
        ModernCol modern;
        Behavior *bModern = &modern;
        bModern->onLateUpdate(0.016);
        bModern->onEnable();
        bModern->onDisable();
        bModern->onDestroy();
        bModern->onCollisionEnter(nullptr, ci);
        bModern->onCollisionStay(nullptr, ci);
        check(modern.lateUpdates == 1 && modern.enables == 1 && modern.disables == 1 &&
                  modern.destroys == 1,
              "Behavior new lifecycle hooks (onLateUpdate/onEnable/onDisable/onDestroy) dispatch");
        check(length(modern.lastEnter.point - Vec3{1.f, 2.f, 3.f}) < 1e-4f &&
                  std::abs(modern.lastEnter.impulse - 12.5f) < 1e-4f &&
                  std::abs(modern.lastStay.impulse - 12.5f) < 1e-4f,
              "Overriding 2-arg onCollisionEnter/Stay receives exact ContactInfo");
    }
}

void waveB2IntegrationTests() {
    struct LifecycleProbe : Behavior {
        int starts = 0;
        int updates = 0;
        int lateUpdates = 0;
        int enables = 0;
        int disables = 0;
        int destroys = 0;
        int fixedFPresses = 0;
        void onStart() override { ++starts; }
        void onUpdate(double) override { ++updates; }
        void onFixedUpdate(double) override {
            if (scene().input.keyPressed(KeyCode::F))
                ++fixedFPresses;
        }
        void onLateUpdate(double) override { ++lateUpdates; }
        void onEnable() override { ++enables; }
        void onDisable() override { ++disables; }
        void onDestroy() override { ++destroys; }
    };

    Blank s;
    Entity e = s.spawn("Probe");
    auto &probe = e.attach<LifecycleProbe>();

    // Sub-step key latching at >60 FPS: frame 1 presses F (0 fixed steps), frame 2 releases (1 fixed step)
    GameInput gi1{};
    gi1.keys[KeyCode::F] = {true, true, false};
    s.tick(0.008, gi1); // < 1/60s -> 0 fixed steps, but latches KeyCode::F pressed
    GameInput gi2{};
    s.tick(0.012, gi2); // accumulates >= 1/60s -> fires fixed step with latched KeyCode::F

    check(probe.starts == 1, "WaveB2: onStart fires once");
    check(probe.updates == 2 && probe.lateUpdates == 2, "WaveB2: onLateUpdate runs once per tick");
    check(probe.fixedFPresses == 1, "WaveB2: GameInput::keys edge latches into fixedUpdate");

    // onDisable / onEnable transitions
    e.get<TagComponent>().active = false;
    s.tick(0.016, gi2);
    check(probe.disables == 1 && probe.enables == 0, "WaveB2: onDisable fires when deactivated");
    check(probe.lateUpdates == 2, "WaveB2: inactive entity skips onLateUpdate");

    e.get<TagComponent>().active = true;
    s.tick(0.016, gi2);
    check(probe.enables == 1, "WaveB2: onEnable fires when reactivated");
    check(probe.lateUpdates == 3, "WaveB2: reactivated entity resumes onLateUpdate");

    // onDestroy fires on entity destruction flush
    int destroyedObserved = 0;
    struct DestroyCounter : Behavior {
        int *out = nullptr;
        explicit DestroyCounter(int *p) : out(p) {}
        void onDestroy() override {
            if (out)
                ++(*out);
        }
    };
    Entity temp = s.spawn("TempDestroy");
    temp.attach<DestroyCounter>(&destroyedObserved);
    s.tick(0.016, gi2); // starts behavior
    temp.destroy();
    s.tick(0.016, gi2); // flushes PendingDestroyComponent
    check(destroyedObserved == 1, "WaveB2: onDestroy fires on entity destroy flush");

    // Serialization round-trip for new Phase B fields
    Blank serSrc;
    Entity agent = serSrc.spawn("Agent");
    auto &cc = agent.emplace<CharacterControllerComponent>();
    cc.layer = PhysicsLayer::Player;
    cc.mask = PhysicsLayer::World | PhysicsLayer::Trigger;
    auto &na = agent.emplace<NavAgentComponent>();
    na.stoppingDistance = 0.85f;
    na.autoBrake = false;
    auto &gm = agent.emplace<GltfModelComponent>();
    gm.path = "Assets/Models/hero.glb";
    gm.blendDuration = 0.35f;
    gm.visible = false;
    gm.castsShadow = false;

    const std::string json = SceneSerializer::serialize(serSrc);
    Blank serDst;
    check(SceneSerializer::deserialize(json, serDst).ok, "WaveB2: deserialize Phase B fields");
    Entity loaded = serDst.findByName("Agent");
    check(loaded.valid(), "WaveB2: loaded Agent entity found");
    check(loaded.get<CharacterControllerComponent>().layer == PhysicsLayer::Player &&
              loaded.get<CharacterControllerComponent>().mask ==
                  (PhysicsLayer::World | PhysicsLayer::Trigger),
          "WaveB2: CharacterControllerComponent layer/mask round-trips");
    check(std::abs(loaded.get<NavAgentComponent>().stoppingDistance - 0.85f) < 1e-4f &&
              loaded.get<NavAgentComponent>().autoBrake == false,
          "WaveB2: NavAgentComponent stoppingDistance/autoBrake round-trips");
    check(std::abs(loaded.get<GltfModelComponent>().blendDuration - 0.35f) < 1e-4f &&
              loaded.get<GltfModelComponent>().visible == false &&
              loaded.get<GltfModelComponent>().castsShadow == false,
          "WaveB2: GltfModelComponent visible/castsShadow/blendDuration round-trips");
}

} // namespace

int main() {
    try {
        lifecycle();
        rayTests();
        streamedScene();
        milestone2AssetsAndAnimation();
        milestone3TransparencyParticlesAtmosphere();
        milestone4UiInputAndSettings();
        milestone5PhysicsAiAndSerialization();
        phase1SecurityAndHardening();
        uiV2AutonomyAndJsonTests();
        phase1EnTTAndJsonTests();
        waveA1SerializationAndSecurityTests();
        waveB1bScriptingAndInputTests();
        waveB2IntegrationTests();
        std::cout << "PASS scene lifecycle, contacts, camera, raycasts, stream disposal, "
                     "v0.3 M2 asset loaders/skinning, v0.3 M3 transparency/particles/trails/ToD, "
                     "v0.3 M4 UI/InputMap/Gamepad/Settings, v0.3 M5 OBB/Sweeps/NavGrid/JSON, "
                     "Phase 1 security/hardening, UI v2 autonomy/TTF/JSON, Wave A1, Wave B1b, "
                     "and Wave B2 integration checks\n";
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
