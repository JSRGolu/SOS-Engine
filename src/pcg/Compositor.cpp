#include "pcg/Compositor.hpp"
#include "pcg/TerrainGenerator.hpp"
#include "pcg/CaveGenerator.hpp"
#include "pcg/FloraScatter.hpp"
namespace sos {
Chunk Compositor::build(const Seeds &seeds, Coord at, unsigned epoch) {
    Chunk chunk;
    buildInto(chunk, seeds, at, epoch);
    return chunk;
}
void Compositor::buildInto(ChunkData &chunk, const Seeds &seeds, Coord at, unsigned epoch) {
    chunk.revision = 0;
    chunk.dirtyMesh = true;
    chunk.dirtyPhysics = true;
    chunk.coord = at;
    chunk.epoch = 3; // No placement products exist before the first composition.
    TerrainGenerator(seeds).generate(chunk);
    restage(chunk, seeds, epoch);
}
void Compositor::restage(Chunk &chunk, const Seeds &seeds, unsigned epoch) {
    unsigned previous = chunk.epoch;
    chunk.epoch = epoch;
    StructureGenerator structures(seeds);
    if (previous > 2 || (previous == 2) != (epoch == 2)) {
        chunk.occupied.fill(false);
        chunk.structures.clear();
        structures.generate(chunk);
    }
    chunk.plants.clear();
    CaveGenerator::carve(chunk, seeds, structures);
    FloraScatter::scatter(chunk, seeds);
}
} // namespace sos
