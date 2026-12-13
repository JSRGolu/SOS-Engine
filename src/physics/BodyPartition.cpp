#include "physics/BodyPartition.hpp"
namespace sos {
std::vector<BodyPartition::Pair> BodyPartition::candidates(std::span<const RigidBody> bodies) {
    if (bodies.size() < 2) return {};
    std::unordered_map<Coord, std::vector<std::size_t>, CoordHash> buckets;
    std::vector<Coord> lower;
    lower.reserve(bodies.size());
    std::vector<Pair> result;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto &b = bodies[i];
        auto extent = b.extent();
        Coord lo = locate(b.position.x - extent.x, b.position.z - extent.z),
              hi = locate(b.position.x + extent.x, b.position.z + extent.z);
        lower.push_back(lo);
        for (auto z = lo.z; z <= hi.z; ++z) {
            for (auto x = lo.x; x <= hi.x; ++x) {
                auto &bucket = buckets[{x, z}];
                for (auto j : bucket) {
                    if (x != std::max(lo.x, lower[j].x) || z != std::max(lo.z, lower[j].z)) {
                        continue;
                    }
                    auto delta = b.position - bodies[j].position,
                         limits = extent + bodies[j].extent();
                    if (std::abs(delta.x) <= limits.x && std::abs(delta.y) <= limits.y &&
                        std::abs(delta.z) <= limits.z) {
                        result.emplace_back(j, i);
                    }
                }
                bucket.push_back(i);
            }
        }
    }
    return result;
}
} // namespace sos
