#include "pcg/BiomeGenerator.hpp"
#include "pcg/Noise.hpp"
namespace sos {
BiomeGenerator::BiomeGenerator(const Seeds &s)
    : temperature(SeedRouter::derive(s, Algorithm::Biome, 0)),
      moisture(SeedRouter::derive(s, Algorithm::Biome, 1)) {}
Climate BiomeGenerator::at(double x, double z) const {
    float hot = smooth(-.17, .17, noise(temperature, x * .014, .51, z * .014));
    float wet = smooth(-.17, .17, noise(moisture, x * .017, 1.43, z * .017));
    return {(1 - hot) * wet, hot * (1 - wet), (1 - hot) * (1 - wet), hot * wet};
}
} // namespace sos
