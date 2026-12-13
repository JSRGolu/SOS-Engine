#pragma once
#include "core/EventQueue.hpp"
#include "mesh/ChunkMesher.hpp"
#include "pcg/TemporalEngine.hpp"
#include <future>
#include <optional>
namespace sos {
/// Plans on focus/configuration changes. Workers own snapshots; publication happens on update().
class ChunkStreamer {
    struct Product {
        ChunkData chunk;
        Mesh mesh;
    };
    struct Job {
        Coord coord;
        unsigned epoch;
        Seed generation, revision;
        std::future<Product> work;
    };
    WorldState &world;
    TemporalEngine &time;
    int radius, budget;
    Seed generation = 0, plannedVersion = 0;
    std::optional<Coord> center;
    Vec3 focus{};
    bool replan = true;
    std::vector<Product> spareBuffers;
    EventQueue requests;
    std::vector<Job> jobs;
    std::vector<Subscription> connections;
    void plan(Coord);
    void launch(Coord);

  public:
    ChunkStreamer(WorldState &, TemporalEngine &, int distance = 3, int perFrame = 2);
    void setFocus(Vec3 value) {
        focus = value;
    }
    std::size_t update(double frameDt);
    int renderDistance() const {
        return radius;
    }
};
} // namespace sos
