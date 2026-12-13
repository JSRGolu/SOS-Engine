#include "render/DebugDraw.hpp"
#include <algorithm>
#include <cmath>

namespace sos {
namespace {
DebugVertex makeVert(Vec3 p, Vec3 c, float a) {
    return {float(p.x), float(p.y), float(p.z), float(c.x), float(c.y), float(c.z), a};
}
void pushTri(std::vector<DebugVertex> &dst, Vec3 a, Vec3 b, Vec3 c, Vec3 col, float alpha) {
    dst.push_back(makeVert(a, col, alpha));
    dst.push_back(makeVert(b, col, alpha));
    dst.push_back(makeVert(c, col, alpha));
}
} // namespace

void DebugDraw::line(Vec3 a, Vec3 b, Vec3 color, float alpha, bool xray) {
    auto &dst = xray ? xrayLines : depthLines;
    dst.push_back(makeVert(a, color, alpha));
    dst.push_back(makeVert(b, color, alpha));
}

void DebugDraw::wireBox(const WorldTransform &wt, Vec3 lo, Vec3 hi, Vec3 color, float alpha,
                        bool xray) {
    Vec3 c[8] = {
        wt.transformPoint({lo.x, lo.y, lo.z}), wt.transformPoint({hi.x, lo.y, lo.z}),
        wt.transformPoint({hi.x, hi.y, lo.z}), wt.transformPoint({lo.x, hi.y, lo.z}),
        wt.transformPoint({lo.x, lo.y, hi.z}), wt.transformPoint({hi.x, lo.y, hi.z}),
        wt.transformPoint({hi.x, hi.y, hi.z}), wt.transformPoint({lo.x, hi.y, hi.z}),
    };
    static constexpr int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                         {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (auto &e : edges)
        line(c[e[0]], c[e[1]], color, alpha, xray);
}

void DebugDraw::wireDiamond(Vec3 center, double r, Vec3 color, float alpha, bool xray) {
    Vec3 px = center + Vec3{r, 0, 0}, nx = center - Vec3{r, 0, 0};
    Vec3 py = center + Vec3{0, r, 0}, ny = center - Vec3{0, r, 0};
    Vec3 pz = center + Vec3{0, 0, r}, nz = center - Vec3{0, 0, r};
    line(px, pz, color, alpha, xray);
    line(pz, nx, color, alpha, xray);
    line(nx, nz, color, alpha, xray);
    line(nz, px, color, alpha, xray);
    for (Vec3 p : {px, nx, pz, nz}) {
        line(p, py, color, alpha, xray);
        line(p, ny, color, alpha, xray);
    }
}

void DebugDraw::wireCircle(Vec3 center, Vec3 axisU, Vec3 axisV, double radius, int segments,
                           Vec3 color, float alpha, bool xray) {
    int n = std::max(8, segments);
    Vec3 prev = center + axisU * radius;
    for (int i = 1; i <= n; ++i) {
        double a = (2.0 * pi * double(i)) / double(n);
        Vec3 cur = center + (axisU * std::cos(a) + axisV * std::sin(a)) * radius;
        line(prev, cur, color, alpha, xray);
        prev = cur;
    }
}

void DebugDraw::quadRibbon(Vec3 a, Vec3 b, double halfWidth, Vec3 viewDir, Vec3 color, float alpha) {
    Vec3 seg = b - a;
    if (length(seg) < 1e-8)
        return;
    Vec3 side = cross(seg, viewDir);
    if (length(side) < 1e-8) {
        Vec3 fallback = std::abs(seg.y) < 0.9 * length(seg) ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        side = cross(seg, fallback);
    }
    side = unit(side) * halfWidth;
    solidQuad(a - side, b - side, b + side, a + side, color, alpha);
}

void DebugDraw::cone(Vec3 baseCenter, Vec3 tip, double radius, int segments, Vec3 color,
                     float alpha) {
    Vec3 axis = tip - baseCenter;
    double len = length(axis);
    if (len < 1e-8 || radius <= 0.0)
        return;
    Vec3 dir = axis * (1.0 / len);
    Vec3 ref = std::abs(dir.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 u = unit(cross(ref, dir));
    Vec3 v = cross(dir, u);
    int n = std::max(6, segments);
    for (int i = 0; i < n; ++i) {
        double a0 = (2.0 * pi * double(i)) / double(n);
        double a1 = (2.0 * pi * double(i + 1)) / double(n);
        Vec3 p0 = baseCenter + (u * std::cos(a0) + v * std::sin(a0)) * radius;
        Vec3 p1 = baseCenter + (u * std::cos(a1) + v * std::sin(a1)) * radius;
        pushTri(xrayTris, p0, p1, tip, color, alpha);
        pushTri(xrayTris, baseCenter, p1, p0, color * 0.72, alpha);
    }
}

void DebugDraw::solidCube(Vec3 center, Vec3 axisX, Vec3 axisY, Vec3 axisZ, double h, Vec3 color,
                          float alpha) {
    Vec3 dx = axisX * h, dy = axisY * h, dz = axisZ * h;
    Vec3 p000 = center - dx - dy - dz;
    Vec3 p100 = center + dx - dy - dz;
    Vec3 p110 = center + dx + dy - dz;
    Vec3 p010 = center - dx + dy - dz;
    Vec3 p001 = center - dx - dy + dz;
    Vec3 p101 = center + dx - dy + dz;
    Vec3 p111 = center + dx + dy + dz;
    Vec3 p011 = center - dx + dy + dz;
    solidQuad(p001, p101, p111, p011, color, alpha);
    solidQuad(p100, p000, p010, p110, color * 0.85, alpha);
    solidQuad(p101, p100, p110, p111, color * 0.92, alpha);
    solidQuad(p000, p001, p011, p010, color * 0.80, alpha);
    solidQuad(p011, p111, p110, p010, color, alpha);
    solidQuad(p000, p100, p101, p001, color * 0.75, alpha);
}

void DebugDraw::ringRibbon(Vec3 center, Vec3 axisU, Vec3 axisV, double radius, double halfWidth,
                           Vec3 viewDir, int segments, Vec3 color, float alpha) {
    int n = std::max(16, segments);
    Vec3 prev = center + axisU * radius;
    for (int i = 1; i <= n; ++i) {
        double a = (2.0 * pi * double(i)) / double(n);
        Vec3 cur = center + (axisU * std::cos(a) + axisV * std::sin(a)) * radius;
        quadRibbon(prev, cur, halfWidth, viewDir, color, alpha);
        prev = cur;
    }
}

void DebugDraw::solidQuad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 color, float alpha) {
    pushTri(xrayTris, p0, p1, p2, color, alpha);
    pushTri(xrayTris, p0, p2, p3, color, alpha);
}

} // namespace sos
