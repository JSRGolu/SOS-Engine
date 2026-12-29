#pragma once
#include "core/Math.hpp"
#include "render/DebugDraw.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace sos {

class Scene;

struct NavMeshSettings {
    float cellSize = 0.3f;
    float cellHeight = 0.2f;
    float agentHeight = 2.0f;
    float agentRadius = 0.5f;
    float agentMaxClimb = 0.5f;
    float agentMaxSlopeDeg = 45.f;
};

/// True 3D multi-level NavMesh & crowd steering powered by Recast & Detour.
class NavMesh {
    struct Impl;
    std::unique_ptr<Impl> impl_;

  public:
    NavMesh();
    ~NavMesh();
    NavMesh(const NavMesh &) = delete;
    NavMesh &operator=(const NavMesh &) = delete;

    static std::shared_ptr<NavMesh> bakeFromScene(const Scene &scene,
                                                  const NavMeshSettings &settings = {});

    bool valid() const;
    std::uint64_t id() const;
    std::vector<Vec3> findPath(const Vec3 &start, const Vec3 &end) const;
    void updateCrowd(double dt, Scene &scene);
    void emitDebug(DebugDraw &dbg) const;

    bool saveBinary(const std::filesystem::path &path) const;
    static std::shared_ptr<NavMesh> loadBinary(const std::filesystem::path &path);
};

} // namespace sos
