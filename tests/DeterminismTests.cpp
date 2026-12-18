#include "pcg/Compositor.hpp"
#include "pcg/BiomeGenerator.hpp"
#include "pcg/TemporalEngine.hpp"
#include "physics/PhysicsEngine.hpp"
#include "render/Camera.hpp"
#include "world/ChunkStreamer.hpp"
#include "core/FixedClock.hpp"
#include "core/ServiceLocator.hpp"
#include "player/FirstPersonController.hpp"
#include "physics/BodyPartition.hpp"
#include "pcg/BiomeType.hpp"
#include <bit>
#include <chrono>
#include <cstring>
#include <iostream>
#include <set>
#include <thread>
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
void physics() {
    WorldState w;
    for (int x = -1; x <= 0; ++x) {
        for (int z = -1; z <= 0; ++z) {
            w.publish(Compositor::build({}, {x, z}, 0));
        }
    }
    PhysicsEngine p(w);
    p.reset(RigidBody::player({0, 16, 0}));
    for (int i = 0; i < 300; ++i) {
        p.fixedUpdate(FixedClock::step);
    }
    auto initial = p.bodies()[0].position;
    for (int i = 0; i < 180; ++i) {
        p.fixedUpdate(FixedClock::step);
        require(p.bodies()[0].grounded, "unstable ground contact");
    }
    require(length(p.bodies()[0].position - initial) < .02 && std::abs(initial.y - 5.9) < .02,
            "capsule drift");
    p.bodies()[0].velocity.y = 5.6;
    p.fixedUpdate(FixedClock::step);
    require(!p.bodies()[0].grounded && p.bodies()[0].position.y > initial.y, "jump blocked");
    RigidBody a, b;
    a.position = {1, 15, 1};
    b.position = {2, 15, 1};
    a.velocity = {3, 0, 0};
    b.velocity = {-3, 0, 0};
    p.reset(a);
    require(p.spawn(b), "resident spawn rejected");
    p.fixedUpdate(FixedClock::step);
    require(p.bodies()[0].velocity.x < 0 && p.bodies()[1].velocity.x > 0,
            "dynamic impulse missing");
    b.shape = Shape::Box;
    require(CollisionWorld::pair(a, b).has_value(), "box contact missing");
}
void caveContacts() {
    WorldState world;
    CollisionWorld collision(world);
    bool ceiling = false, wall = false;
    for (int z = -3; z <= 3 && !(ceiling && wall); ++z) {
        for (int x = -3; x <= 3 && !(ceiling && wall); ++x) {
            Coord coord{x, z};
            world.publish(Compositor::build({}, coord, 1));
            const auto &chunk = *world.find(coord);
            for (const auto &box : chunk.structures) {
                RigidBody probe;
                probe.position = origin(coord) + box.center;
                auto hit = collision.deepest(probe);
                wall |= hit && hit->depth >= probe.radius;
            }
            auto mesh = MarchingCubes::extract(chunk, {});
            for (size_t i = 0; i < mesh.size(); i += 3) {
                auto v = mesh[i];
                if (v.ny > -.75) {
                    continue;
                }
                Vec3 center{};
                for (int j = 0; j < 3; ++j) {
                    auto a = mesh[i + j];
                    center += Vec3{a.x, a.y, a.z} * (1.0f / 3.0f);
                }
                if (center.x < 1 || center.x > Side - 1 || center.z < 1 || center.z > Side - 1 ||
                    center.y > chunk.height(center.x, center.z) - 2) {
                    continue;
                }
                center += origin(coord);
                require(std::abs(collision.field(center).value()) < 1e-4,
                        "mesh and collision field disagree");
                RigidBody probe;
                probe.radius = .25;
                probe.position = center + Vec3{v.nx, v.ny, v.nz} * .08f;
                auto hit = collision.deepest(probe);
                if (hit && hit->normal.y < -.6) {
                    ceiling = true;
                    break;
                }
            }
        }
    }
    require(ceiling && wall, "missing subterranean ceiling or masonry contact");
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
    PhysicsEngine physics(world);
    physics.reset(RigidBody::player({35, 20, 35}));
    RigidBody box;
    box.shape = Shape::Box;
    box.position = {36, 22, 36};
    physics.spawn(box);
    auto slot = &physics.bodies()[1];
    physics.bodies()[1].position = {1000, 10, 1000};
    physics.update(0);
    require(physics.spawn(box) && &physics.bodies()[1] == slot &&
                physics.bodies()[1].position == box.position,
            "body slot not reset");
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
void partition() {
    std::vector<RigidBody> bodies(4);
    bodies[0].position = {-.1, 0, 0};
    bodies[1].position = {.1, 0, 0};
    bodies[2].position = {-.1, 100, 0};
    bodies[3].position = {2000000, 0, -2000000};
    auto pairs = BodyPartition::candidates(bodies);
    require(pairs == std::vector<BodyPartition::Pair>{{0, 1}},
            "multi-cell pair lost, duplicated or false positive");
}
void commandsAndStates() {
    WorldState world;
    for (int z = -1; z <= 0; ++z) {
        for (int x = -1; x <= 0; ++x) {
            world.publish(Compositor::build({}, {x, z}, 0));
        }
    }
    PhysicsEngine physics(world);
    FirstPersonController player(physics, world);
    player.spawn();
    struct Receiver : CommandReceiver {
        FirstPersonController &p;
        int epochs = 0, spawns = 0, seeds = 0;
        explicit Receiver(FirstPersonController &player) : p(player) {}
        void move(Movement m) override {
            p.move(m);
        }
        void look(double x, double y) override {
            p.camera.look(x, y);
        }
        void jump() override {
            p.jump();
        }
        void toggleFly() override {
            p.toggleFly();
        }
        void regenerateSeeds() override {
            ++seeds;
        }
        void cycleEpoch() override {
            ++epochs;
        }
        void spawnBody() override {
            ++spawns;
        }
        void toggleWire() override {}
        void applySeeds(Seeds) override {}
    } receiver(player);
    auto tick = [&] {
        player.fixedUpdate(FixedClock::step);
        physics.fixedUpdate(FixedClock::step);
        player.afterPhysics();
    };
    for (int i = 0; i < 100; ++i) {
        tick();
    }
    require(player.mode() == MotionMode::Grounded, "ground state");
    JumpCommand{}.execute(receiver);
    tick();
    require(player.mode() == MotionMode::Airborne && player.body().velocity.y > 4,
            "grounded jump transition");
    JumpCommand{}.execute(receiver);
    auto speed = player.body().velocity.y;
    tick();
    require(player.body().velocity.y < speed, "air jump");
    ToggleFlyCommand{}.execute(receiver);
    auto start = player.camera.position;
    MoveCommand({1, 0, 0, true}).execute(receiver);
    player.update(.1);
    tick();
    require(player.flying() && length(player.camera.position - start) > 2, "fly command or update");
    ToggleFlyCommand{}.execute(receiver);
    require(!player.flying(), "flight exit");
    SpawnBodyCommand{}.execute(receiver);
    RegenerateSeedsCommand{}.execute(receiver);
    CycleEpochCommand{}.execute(receiver);
    require(receiver.spawns == 1 && receiver.seeds == 1 && receiver.epochs == 1,
            "command receiver mismatch");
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
} // namespace
int main() {
    try {
        for (auto [name, test] : std::initializer_list<std::pair<const char *, void (*)()>>{
                 {"bit-exact positive and negative generation", determinism},
                 {"isolated seed edits", isolation},
                 {"four-biome coverage", biomes},
                 {"cross-epoch density and mesh seams", seams},
                 {"budgeted streaming, eviction and stale jobs", streaming},
                 {"ground stability and dynamic impulses", physics},
                 {"cave ceilings and ruin contacts", caveContacts},
                 {"camera basis and pitch limits", cameraBasis},
                 {"typed observer lifetime and frame-budgeted FIFO", notificationsAndQueue},
                 {"chunk and body slot reuse", pooling},
                 {"independent mesh and collider dirty flags", dirtyFlags},
                 {"spatial partition boundary pairs", partition},
                 {"commands, movement states and fixed clock", commandsAndStates},
                 {"temporal replay", epochs},
                 {"all seeds randomized", randomization}}) {
            test();
            std::cout << "PASS  " << name << '\n';
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL  " << e.what() << '\n';
        return 1;
    }
}
