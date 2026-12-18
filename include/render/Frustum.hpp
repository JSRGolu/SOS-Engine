#pragma once
#include "core/Math.hpp"
#include "render/Projection.hpp"
#include <array>
#include <cmath>
namespace sos {
/// Six camera-relative frustum planes derived directly from SOS's Projection and camera basis.
/// Every plane points inward: dot(normal, relPos) + d >= 0 means inside the frustum.
struct Frustum {
    struct Plane {
        Vec3 normal{};
        double d = 0;
    };
    std::array<Plane, 6> planes{}; // Left, Right, Bottom, Top, Near, Far
    Vec3 forward{};
    double focal = 1.57;

    static Frustum fromCamera(Vec3 forward, Vec3 right, double aspect, const Projection &proj) {
        Frustum fr;
        fr.forward = forward;
        fr.focal = proj.focal;
        Vec3 up = cross(right, forward);
        double fx = proj.focal / std::max(aspect, 1e-4);
        double fy = proj.focal;
        double nearPlane =
            proj.depthScale + 1.f > 1e-5f ? double(-proj.depthBias) / (double(proj.depthScale) + 1.) : .08;
        double farPlane =
            proj.depthScale - 1.f > 1e-7f ? double(-proj.depthBias) / (double(proj.depthScale) - 1.) : 1000.;
        auto makePlane = [](Vec3 n, double dist) {
            double len = length(n);
            return len > 1e-12 ? Plane{n * float(1.0 / len), dist / len} : Plane{{0, 0, -1}, dist};
        };
        fr.planes[0] = makePlane(forward + right * float(fx), 0.);  // Left
        fr.planes[1] = makePlane(forward - right * float(fx), 0.);  // Right
        fr.planes[2] = makePlane(forward + up * float(fy), 0.);     // Bottom
        fr.planes[3] = makePlane(forward - up * float(fy), 0.);     // Top
        fr.planes[4] = makePlane(forward, -nearPlane);       // Near
        fr.planes[5] = makePlane(forward * (-1.0f), farPlane); // Far
        return fr;
    }

    /// True if a camera-relative sphere intersects or lies inside the frustum.
    bool containsSphere(Vec3 relCenter, double radius) const {
        for (const auto &p : planes)
            if (dot(p.normal, relCenter) + p.d < -radius)
                return false;
        return true;
    }

    /// True if a camera-relative axis-aligned box [relMin, relMax] intersects the frustum.
    bool containsBox(Vec3 relMin, Vec3 relMax) const {
        for (const auto &p : planes) {
            Vec3 positive{p.normal.x >= 0 ? relMax.x : relMin.x,
                          p.normal.y >= 0 ? relMax.y : relMin.y,
                          p.normal.z >= 0 ? relMax.z : relMin.z};
            if (dot(p.normal, positive) + p.d < 0.)
                return false;
        }
        return true;
    }

    /// Approximate projected vertical NDC radius of a camera-relative sphere.
    double projectedRadius(Vec3 relCenter, double radius) const {
        double depth = dot(relCenter, forward);
        return radius * focal / std::max(depth, .05);
    }
};
} // namespace sos
