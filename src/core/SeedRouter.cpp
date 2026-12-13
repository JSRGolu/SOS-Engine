#include "core/SeedRouter.hpp"
#include <random>
namespace sos {
Seed mix(Seed v) {
    // SplitMix64 finalizer: unsigned overflow and xor shifts diffuse every input bit.
    v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
    v = (v ^ (v >> 27)) * 0x94d049bb133111ebULL;
    return v ^ (v >> 31);
}
Seed SeedRouter::derive(const Seeds &s, Algorithm a, unsigned layer, std::int64_t x, std::int64_t z,
                        unsigned epoch) {
    Seed h = mix(s.world ^ s.algorithm.at(static_cast<unsigned>(a)));
    for (Seed key : std::array<Seed, 5>{static_cast<Seed>(a), layer, static_cast<Seed>(x),
                                        static_cast<Seed>(z), epoch}) {
        h = mix(h + 0x9e3779b97f4a7c15ULL + key);
    }
    return h;
}
double Random::next() {
    return double(mix(state += 0x9e3779b97f4a7c15ULL) >> 11) * 0x1.0p-53;
}
void Seeds::randomize() {
    std::random_device device;
    auto renew = [&](Seed &seed) {
        Seed value;
        do {
            value = (Seed(device()) << 32) ^ device();
        } while (value == seed);
        seed = value;
    };
    renew(world);
    for (auto &seed : algorithm) {
        renew(seed);
    }
}
} // namespace sos
