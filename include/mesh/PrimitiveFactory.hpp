#pragma once
#include "scene/MeshComponent.hpp"
namespace sos {
/// Primitives extend one unit from their origin. Plane lies in XZ.
class PrimitiveFactory {
  public:
    static MeshAsset createCube();
    static MeshAsset createSphere();
    static MeshAsset createPlane();
    static MeshAsset createCylinder();
    static MeshAsset fromChunk(const ChunkData &, const Seeds &);
};
} // namespace sos
