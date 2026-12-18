#include "core/FixedClock.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Scene.hpp"
#include "world/ChunkStreamer.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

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

        std::cout << "PASS headless simulation: streaming + Jolt CharacterVirtual, loads=" << loads
                  << " unloads=" << unloads << '\n';
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
