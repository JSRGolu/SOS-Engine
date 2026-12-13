#pragma once
#include "core/Math.hpp"
#include "scene/TransformComponent.hpp"
#include <vector>

namespace sos {

struct DebugVertex {
    float x = 0.f, y = 0.f, z = 0.f;
    float r = 1.f, g = 1.f, b = 1.f, a = 1.f;
};

/// Pure SosCore (headless) 3D debug geometry collector for editor grids, selection bounds,
/// and macOS-safe solid/ribbon 3D gizmos (all GL_LINES stay width 1.0f).
class DebugDraw {
  public:
    std::vector<DebugVertex> depthLines; // Depth-tested GL_LINES (grid, world bounds)
    std::vector<DebugVertex> xrayLines;  // No-depth GL_LINES (selection wireframes, guides)
    std::vector<DebugVertex> xrayTris;   // No-depth GL_TRIANGLES (gizmo shafts, cones, cubes, rings)

    void clear() {
        depthLines.clear();
        xrayLines.clear();
        xrayTris.clear();
    }
    bool empty() const { return depthLines.empty() && xrayLines.empty() && xrayTris.empty(); }

    void line(Vec3 a, Vec3 b, Vec3 color, float alpha = 1.f, bool xray = false);
    void wireBox(const WorldTransform &wt, Vec3 localMin, Vec3 localMax, Vec3 color,
                 float alpha = 1.f, bool xray = false);
    void wireDiamond(Vec3 center, double radius, Vec3 color, float alpha = 1.f, bool xray = false);
    void wireCircle(Vec3 center, Vec3 axisU, Vec3 axisV, double radius, int segments, Vec3 color,
                    float alpha = 1.f, bool xray = false);
    void quadRibbon(Vec3 a, Vec3 b, double halfWidth, Vec3 viewDir, Vec3 color, float alpha = 1.f);
    void cone(Vec3 baseCenter, Vec3 tip, double radius, int segments, Vec3 color,
              float alpha = 1.f);
    void solidCube(Vec3 center, Vec3 axisX, Vec3 axisY, Vec3 axisZ, double halfSize, Vec3 color,
                   float alpha = 1.f);
    void ringRibbon(Vec3 center, Vec3 axisU, Vec3 axisV, double radius, double halfWidth,
                    Vec3 viewDir, int segments, Vec3 color, float alpha = 1.f);
    void solidQuad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 color, float alpha = 1.f);
};

} // namespace sos
