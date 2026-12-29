#include "pcg/Compositor.hpp"
#include "pcg/BiomeGenerator.hpp"
#include "pcg/TemporalEngine.hpp"
#include "render/Camera.hpp"
#include "world/ChunkStreamer.hpp"
#include "core/FixedClock.hpp"
#include "core/Profile.hpp"
#include "core/ServiceLocator.hpp"
#include "pcg/BiomeType.hpp"
#include "render/FrameStats.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Entity.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include <bit>
#include <chrono>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <thread>

// Verbatim JumpPad example from README.md (compiled and executed below to guarantee parity).
class JumpPad final : public sos::Behavior {
    float launchSpeed_ = 12.f;
    std::string sfxPath_ = "assets/audio/jump.ogg";

  public:
    JumpPad() = default;
    explicit JumpPad(const sos::BehaviorRegistry::PropertyMap &props) {
        sos::PropertyBag bag{&props};
        launchSpeed_ = bag.getFloat("launchSpeed", 12.f);
        sfxPath_ = bag.getString("sfxPath", "assets/audio/jump.ogg");
    }

    void onTriggerEnter(sos::Entity *other) override {
        if (!other || !other->valid())
            return;
        if (auto *cc = other->tryGet<sos::CharacterControllerComponent>()) {
            cc->velocity.y = launchSpeed_;
        } else if (auto *rb = other->tryGet<sos::RigidBodyComponent>()) {
            rb->velocity.y = launchSpeed_;
        }
        if (!sfxPath_.empty()) {
            scene().audio.playAt(sfxPath_, entity().transform().position, 0.85f);
        }
    }
};
SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS(
    "JumpPad", JumpPad, {{"launchSpeed", "12.0"}, {"sfxPath", "assets/audio/jump.ogg"}});

using namespace sos;
namespace {
void require(bool value, const char *message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
template <class T> bool bits(const T &a, const T &b) {
    return std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0;
}
void determinism() {
    Seeds s;
    for (auto c : {Coord{3, 2}, Coord{-5, -7}}) {
        for (unsigned t : {0u, 1u, 2u}) {
            auto a = Compositor::build(s, c, t), b = Compositor::build(s, c, t);
            require(bits(a.heights, b.heights) && bits(a.climate, b.climate) &&
                        bits(a.field, b.field) && a.occupied == b.occupied,
                    "lattice changed");
            require(a.structures == b.structures && a.plants == b.plants, "placement changed");
            auto ma = ChunkMesher::build(a, s), mb = ChunkMesher::build(b, s);
            require(ma.size() == mb.size() && bits(ma, mb), "mesh differs");
        }
    }
}
void isolation() {
    Seeds a, b;
    b.algorithm[4]++;
    bool changed = false;
    for (int x = -1; x <= 1; ++x) {
        auto original = Compositor::build(a, {x, 0}, 2), edit = Compositor::build(b, {x, 0}, 2);
        require(bits(original.field, edit.field) && bits(original.heights, edit.heights) &&
                    bits(original.climate, edit.climate) && original.structures == edit.structures,
                "flora leaked upstream");
        changed |= original.plants != edit.plants;
    }
    require(changed, "flora edit had no effect");
    require(SeedRouter::derive(a, Algorithm::Caves, 0, -2, 3, 1) !=
                SeedRouter::derive(a, Algorithm::Caves, 0, 2, 3, 1),
            "coordinate routes collide");
}
void biomes() {
    BiomeGenerator climate(Seeds{});
    std::set<int> seen;
    for (int z = -400; z <= 400; z += 8) {
        for (int x = -400; x <= 400; x += 8) {
            auto b = climate.at(x, z);
            double sum = 0;
            for (auto w : b) {
                sum += w;
            }
            require(std::abs(sum - 1) < 1e-6, "invalid blend");
            auto peak = std::max_element(b.begin(), b.end());
            if (*peak > .8) {
                seen.insert(int(peak - b.begin()));
            }
        }
    }
    require(seen.size() == 4, "missing biome");
}
using EdgePoint = std::array<float,5>;
std::set<EdgePoint> boundary(const Mesh &mesh, bool east, float face) {
    std::set<EdgePoint> points;
    for (auto v : mesh) {
        if ((east ? v.x : v.z) == face) {
            points.insert({east ? v.z : v.x, v.y, v.nx, v.ny, v.nz});
        }
    }
    return points;
}
void seams() {
    Seeds seeds;
    for (bool east : {false, true}) {
        for (auto coord : {Coord{-1, -1}, Coord{4, 2}}) {
            Coord neighbor{coord.x + east, coord.z + !east};
            // Opposite epochs must agree even during a budgeted rolling replacement.
            auto a = Compositor::build(seeds, coord, 0), b = Compositor::build(seeds, neighbor, 2);
            for (int k = 0; k < Width; ++k) {
                int ax = east ? Cells : k, az = east ? k : Cells, bx = east ? 0 : k,
                    bz = east ? k : 0;
                require(a.climate[az * Width + ax] == b.climate[bz * Width + bx] &&
                            a.heights[az * Width + ax] == b.heights[bz * Width + bx],
                        "surface seam");
                for (int j = 0; j <= Levels; ++j) {
                    require(a.sample(ax, j, az) == b.sample(bx, j, bz), "density seam");
                }
            }
            auto left = boundary(MarchingCubes::extract(a, seeds), east, Side),
                 right = boundary(MarchingCubes::extract(b, seeds), east, 0);
            require(!left.empty() && left == right, "mesh boundary mismatch");
        }
    }
}
void streaming() {
    WorldState world;
    std::unordered_map<Coord, int, CoordHash> uploaded;

    TemporalEngine time;
    ChunkStreamer s(world, time, 1, 2);
    auto loaded = world.loaded.observe([&](const OnChunkLoaded &e) {
        if (e.chunk.dirtyMesh) {
            require(e.mesh && !e.mesh->empty(), "empty upload");
            ++uploaded[e.chunk.coord];
        }
    });
    auto unloaded =
        world.unloaded.observe([&](const OnChunkUnloaded &e) { uploaded.erase(e.coord); });
    auto settle = [&](Coord center, unsigned epoch) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        for (;;) {
            s.setFocus(origin(center) + Vec3{1, 10, 1});
            require(s.update(1. / 60.) <= 2, "frame budget exceeded");
            bool ready = true;
            for (int x = -1; x <= 1; ++x) {
                for (int z = -1; z <= 1; ++z) {
                    auto c = world.find({center.x + x, center.z + z});
                    ready &= c && c->epoch == epoch;
                }
            }
            if (ready) {
                break;
            }
            require(std::chrono::steady_clock::now() < deadline, "worker timeout");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(world.residents().size() == uploaded.size() && uploaded.size() <= 25,
                "CPU/GPU eviction mismatch");
    };
    require(locate(-.01, -32.01) == Coord{-1, -2}, "negative floor division");
    settle({0, 0}, 0);
    settle({-1, 0}, 0);
    settle({-400003, 700002}, 0);
    require(!world.find({0, 0}), "origin leaked");
    time.jump(2);
    settle({-400003, 700002}, 2);
    s.setFocus({});
    s.update(1. / 60.);
    Seeds next;
    next.randomize();
    world.regenerate(next);
    time.jump(0);
    require(uploaded.empty() && world.residents().empty(), "reset retained colliders");
    settle({0, 0}, 0);
    require(bits(world.find({0, 0})->field, Compositor::build(next, {0, 0}, 0).field),
            "stale async result");
}
void cameraBasis() {
    Camera c;
    c.look(50000, -50000);
    require(std::abs(c.pitch - 89 * pi / 180) < 1e-10 && std::abs(c.yaw) <= pi,
            "upper pitch or yaw wrap");
    c.look(-60000, 100000);
    require(std::abs(c.pitch + 89 * pi / 180) < 1e-10, "lower pitch");
    require(std::abs(length(c.forward()) - 1) < 1e-5 &&
                std::abs(dot(c.right(), c.forward())) < 1e-5,
            "camera basis");
}
void epochs() {
    Seeds s;
    TemporalEngine t;
    auto a = Compositor::build(s, {1, 1}, t.epoch());
    t.next();
    auto b = Compositor::build(s, {1, 1}, t.epoch());
    require(bits(a.heights, b.heights) && !bits(a.field, b.field), "erosion stage failed");
    Compositor::restage(b, s, 2);
    auto fresh = Compositor::build(s, {1, 1}, 2);
    require(bits(b.field, fresh.field) && b.plants == fresh.plants &&
                b.structures == fresh.structures,
            "incremental epoch divergence");
    t.next();
    t.next();
    require(t.epoch() == 0 && bits(a.field, Compositor::build(s, {1, 1}, t.epoch()).field),
            "epoch replay");
}
void notificationsAndQueue() {
    Signal<int> signal;
    int seen = 0;
    {
        auto sub = signal.observe([&](int n) { seen += n; });
        signal.notify(4);
    }
    signal.notify(8);
    require(seen == 4, "subscription lifetime");
    EventQueue queue;
    std::vector<int> order;
    std::thread producer([&] {
        for (int i = 0; i < 8; ++i) {
            queue.post([&, i] { order.push_back(i); });
        }
    });
    producer.join();
    require(queue.dispatch(2) == 2 && queue.size() == 6, "dispatch exceeded budget");
    queue.post([&] {
        queue.post([&] { order.push_back(9); });
        order.push_back(8);
    });
    queue.dispatch(20);
    require(queue.size() == 1, "recursive event ran in same batch");
    queue.dispatch(1);
    for (int i = 0; i < 10; ++i) {
        require(order.at(i) == i, "FIFO order");
    }
}
void pooling() {
    ObjectPool<ChunkData> pool(2);
    auto &first = pool.acquire();
    auto address = first.field.data();
    pool.acquire().coord = {1, 1};
    require(pool.full(), "pool capacity");
    pool.release(0);
    require(pool.live()[0].coord == Coord{1, 1}, "dense swap");
    require(pool.acquire().field.data() == address, "chunk buffer not reused");
    bool rejected = false;
    try {
        pool.acquire();
    } catch (const std::length_error &) {
        rejected = true;
    }
    require(rejected, "pool overflow");
    WorldState world;
    auto c = Compositor::build({}, {0, 0}, 0);
    world.publish(c);
    auto old = world.find({0, 0})->field.data();
    world.evict({0, 0});
    c.coord = {1, 1};
    world.publish(c);
    require(world.find(c.coord)->field.data() == old, "resident pool discarded allocation");
}
void dirtyFlags() {
    WorldState w;
    TemporalEngine time;
    ChunkStreamer stream(w, time, 1, 2);
    int meshes = 0, colliders = 0;
    auto sub = w.loaded.observe([&](const OnChunkLoaded &e) {
        if (e.chunk.coord != Coord{}) {
            return;
        }
        if (e.chunk.dirtyMesh) {
            require(e.mesh && !e.mesh->empty(), "missing dirty mesh");
            ++meshes;
        } else {
            require(!e.mesh, "clean mesh re-extracted");
        }
        if (e.chunk.dirtyPhysics) {
            ++colliders;
        }
    });
    auto until = [&](int m, int p) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (meshes != m || colliders != p || w.residents().size() != 9) {
            stream.update(.016);
            require(std::chrono::steady_clock::now() < deadline, "dirty work timeout");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    until(1, 1);
    for (int i = 0; i < 10; ++i) {
        stream.update(.016);
    }
    require(meshes == 1 && colliders == 1, "clean work repeated");
    w.invalidate({}, false, true);
    until(1, 2);
    w.invalidate({}, true, false);
    until(2, 2);
    require(!w.find({})->dirtyMesh && !w.find({})->dirtyPhysics, "flags not acknowledged");
}
void fixedClockOnly() {
    FixedClock clock;
    int steps = 0;
    for (int i = 0; i < 120; ++i) {
        clock.advance(1. / 120, [&](double dt) {
            require(dt == FixedClock::step, "variable physics dt");
            ++steps;
        });
    }
    require(steps == 60, "clock drift");
    ServiceLocator first, second;
    Seeds one, two;
    first.provide(one);
    second.provide(two);
    require(&first.get<Seeds>() != &second.get<Seeds>(), "global service leakage");
    require(&biomeTypes()[0] == &biomeTypes().front(), "biome identity");
}
void randomization() {
    Seeds s;
    for (int i = 0; i < 12; ++i) {
        auto old = s;
        s.randomize();
        require(s.world != old.world, "world seed retained");
        for (size_t j = 0; j < 5; ++j) {
            require(s.algorithm[j] != old.algorithm[j], "layer seed retained");
        }
    }
}

void frameProfilerAndStats() {
    auto &prof = FrameProfiler::instance();
    prof.reset();

    SOS_PROFILE_FRAME();
    {
        SOS_PROFILE_SCOPE_N("Scene::tick");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    {
        SOS_PROFILE_SCOPE_N("JoltWorld::step");
        SOS_PROFILE_SCOPE_N("NavMesh::updateCrowd");
    }
    {
        SOS_PROFILE_SCOPE_N("Filament::renderScene");
    }
    {
        SOS_PROFILE_SCOPE_N("GameHost::uiAndHud");
    }
    {
        SOS_PROFILE_SCOPE_N("Scene::tick");
    }
    SOS_PROFILE_FRAME();

    require(prof.frameIndex() == 2, "expected 2 frame rotations");
    require(prof.lastFrameMs() >= 0.5, "expected measured frame duration");
    require(prof.scopeCalls("Scene::tick") == 2, "expected 2 Scene::tick calls");
    require(prof.scopeCalls("JoltWorld::step") == 1, "expected 1 JoltWorld::step call");
    require(prof.scopeMs("Scene::tick") >= 0.5, "expected non-zero Scene::tick ms");
    require(prof.scopeMs("Missing::scope") == 0.0, "expected 0 for missing scope");
    require(prof.lastFrameScopes().size() == 5, "expected 5 distinct scopes in snapshot");

    FrameStatsTracker tracker;
    for (int i = 0; i < 10; ++i)
        tracker.recordFrame(10.0);
    for (int i = 0; i < 60; ++i)
        tracker.recordFrame(20.0);
    require(tracker.sampleCount() == FrameStatsTracker::kWindowSize, "expected 60-sample window");
    require(std::abs(tracker.averageFrameMs() - 20.0) < 1e-6, "expected rolling average of 20 ms");
    require(std::abs(tracker.averageFps() - 50.0) < 1e-4, "expected 50 FPS");

    FrameStats st = tracker.sample(16.0);
    require(st.simMs >= 0.5, "FrameStatsTracker did not populate Scene::tick simMs");
    require(st.physicsMs >= 0.0 && st.navMs >= 0.0 && st.renderCpuMs >= 0.0 && st.uiMs >= 0.0,
            "FrameStatsTracker negative subsystem timing");

    SOS_PROFILE_FRAME();
    require(prof.lastFrameScopes().empty(), "expected empty scopes after idle frame");
}

struct MockAudioBackend final : public IAudioBackend {
    int playAtCalls = 0;
    std::string lastClip;
    Vec3 lastPos{};

    std::uint64_t playOneShot(std::string_view, float, float, AudioBus) override { return 1; }
    std::uint64_t playAt(std::string_view path, const Vec3 &pos, float, float, float, float,
                         AudioBus) override {
        ++playAtCalls;
        lastClip = std::string(path);
        lastPos = pos;
        return std::uint64_t(playAtCalls);
    }
    void playMusic(std::string_view, float, float) override {}
    void stopMusic(float) override {}
    void setMusicVolume(float) override {}
    void setBusVolume(AudioBus, float) override {}
    void setBusMuted(AudioBus, bool) override {}
    void stopAll(float, bool) override {}
    void sync(Scene &, double, bool, const Vec3 &, const Vec3 &, const Vec3 &) override {}
};

void readmeJumpPadExample() {
    auto &reg = BehaviorRegistry::global();
    require(reg.has("JumpPad"), "JumpPad not registered via SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS");
    auto defProps = reg.defaultProperties("JumpPad");
    require(defProps["launchSpeed"] == "12.0", "JumpPad default launchSpeed mismatch");

    struct TestScene final : public Scene {
        void build() override {}
    } scene;
    MockAudioBackend mockAudio;
    scene.audio.attach(&mockAudio);

    Entity pad = scene.spawn("Pad", {0.f, 0.5f, 0.f});
    pad.emplace<ColliderComponent>(ColliderComponent{
        Shape::Box, {1.5f, 0.5f, 1.5f}, 0.5, 0.0, true, PhysicsLayer::Trigger, PhysicsLayer::All});
    ScriptComponent sc;
    sc.behaviorId = "JumpPad";
    sc.properties["launchSpeed"] = "15.5";
    pad.emplace<ScriptComponent>(std::move(sc));

    Entity runner = scene.spawn("Runner", {-0.5f, 0.8f, 0.f});
    CharacterControllerComponent cc;
    cc.radius = 0.35f;
    cc.height = 1.6f;
    runner.emplace<CharacterControllerComponent>(cc);

    Entity crate = scene.spawn("Crate", {0.6f, 0.8f, 0.f});
    crate.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {0.3f, 0.3f, 0.3f}});
    crate.emplace<RigidBodyComponent>();

    for (int i = 0; i < 12; ++i)
        scene.tick(1.0 / 60.0, GameInput{});

    require(mockAudio.playAtCalls >= 2, "JumpPad did not trigger spatial audio playAt");
    require(mockAudio.lastClip == "assets/audio/jump.ogg", "JumpPad audio clip mismatch");
    require(runner.transform().position.y > 1.2f, "JumpPad did not launch CharacterController");
    require(crate.transform().position.y > 1.2f, "JumpPad did not launch RigidBody");
}
} // namespace
int main() {
    try {
        for (auto [name, test] : std::initializer_list<std::pair<const char *, void (*)()>>{
                 {"bit-exact positive and negative generation", determinism},
                 {"isolated seed edits", isolation},
                 {"four-biome coverage", biomes},
                 {"cross-epoch density and mesh seams", seams},
                 {"budgeted streaming, eviction and stale jobs", streaming},
                 {"camera basis and pitch limits", cameraBasis},
                 {"typed observer lifetime and frame-budgeted FIFO", notificationsAndQueue},
                 {"chunk slot reuse", pooling},
                 {"independent mesh and collider dirty flags", dirtyFlags},
                 {"fixed clock cadence", fixedClockOnly},
                 {"temporal replay", epochs},
                 {"all seeds randomized", randomization},
                 {"frame profiler and FrameStatsTracker", frameProfilerAndStats},
                 {"README JumpPad compile and execution", readmeJumpPadExample}}) {
            test();
            std::cout << "PASS  " << name << '\n';
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL  " << e.what() << '\n';
        return 1;
    }
}
