#include "mesh/PrimitiveFactory.hpp"
#include "mesh/ChunkMesher.hpp"
namespace sos {
MeshAsset PrimitiveFactory::createCube() {
    static const auto mesh = [] {
        Mesh m;
        ChunkMesher::box(m, {{}, {1, 1, 1}}, {1, 1, 1});
        return std::make_shared<Mesh>(std::move(m));
    }();
    return mesh;
}
MeshAsset PrimitiveFactory::createSphere() {
    static const auto mesh = [] {
        auto m = ChunkMesher::sphere();
        for (auto &v : m)
            v.r = v.g = v.b = 1;
        return std::make_shared<Mesh>(std::move(m));
    }();
    return mesh;
}
MeshAsset PrimitiveFactory::createPlane() {
    static const auto mesh = [] {
        Mesh m;
        Vec3 white{1, 1, 1}, up{0, 1, 0};
        triangle(m, {-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, white, up);
        triangle(m, {-1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, white, up);
        return std::make_shared<Mesh>(std::move(m));
    }();
    return mesh;
}
MeshAsset PrimitiveFactory::createCylinder() {
    static const auto mesh = [] {
        Mesh m;
        Vec3 white{1, 1, 1}, height{0, 2, 0};
        for (int i = 0; i < 24; ++i) {
            auto rim = [](int j) { return Vec3{std::cos(j * pi / 12), -1, std::sin(j * pi / 12)}; };
            auto a = rim(i), b = rim(i + 1), normal = Vec3{a.x + b.x, 0, a.z + b.z};
            auto sideStart=m.size();
            triangle(m, a, b, b + height, white, normal);
            triangle(m, a, b + height, a + height, white, normal);
            for (size_t k=sideStart;k<m.size();++k) {
                m[k].nx=m[k].x; m[k].ny=0; m[k].nz=m[k].z;
            }
            triangle(m, {0, -1, 0}, a, b, white, {0, -1, 0});
            triangle(m, {0, 1, 0}, a + height, b + height, white, {0, 1, 0});
        }
        return std::make_shared<Mesh>(std::move(m));
    }();
    return mesh;
}
MeshAsset PrimitiveFactory::fromChunk(const ChunkData &c, const Seeds &seeds) {
    return std::make_shared<Mesh>(ChunkMesher::build(c, seeds));
}
} // namespace sos
