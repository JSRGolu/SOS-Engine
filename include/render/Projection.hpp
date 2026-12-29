#pragma once
#include "physics/Ray.hpp"
#include "render/Camera.hpp"
#include <optional>
namespace sos {
/// The single perspective definition shared by the scene shaders, the sky and picking.
/// Normalized device coordinates run from -1 to 1, with +Y up. Aspect is width over height.
struct Projection {
    /// Cotangent of half the vertical field of view. 1.57 is about 65 degrees.
    double focal = 1.57;
    /// Clip depth = depthScale * viewDepth + depthBias. The defaults place the near plane at
    /// 0.08 and the far plane at 1000 world units.
    float depthScale = 1.00016f, depthBias = -.160013f;
    double nearPlane = 0.08, farPlane = 1000.0;

    static Projection perspective(double focal, double nearPlane, double farPlane) {
        Projection p;
        p.focal = focal;
        p.nearPlane = nearPlane;
        p.farPlane = farPlane;
        p.depthScale = float((farPlane + nearPlane) / (farPlane - nearPlane));
        p.depthBias = float(-2 * farPlane * nearPlane / (farPlane - nearPlane));
        return p;
    }
    double verticalFovDegrees() const {
        return 2.0 * std::atan(1.0 / std::max(focal, 1e-4)) * (180.0 / pi);
    }
    static double focalFromFovDegrees(double degrees) {
        double rad = std::clamp(degrees, 10.0, 150.0) * (pi / 180.0);
        return 1.0 / std::tan(rad * 0.5);
    }
    /// World-space ray through a normalized device coordinate.
    Ray ray(const Camera &camera, double ndcX, double ndcY, double aspect) const {
        auto f = camera.forward(), r = camera.right(), u = cross(r, f);
        return {camera.position,
                unit(f + r * float(ndcX * aspect / focal) + u * float(ndcY / focal))};
    }
    struct Projected {
        double x, y, depth; // NDC x and y, view-space depth along the camera's forward axis
    };
    /// Projects a world point. Empty when the point is not in front of the camera.
    std::optional<Projected> project(const Camera &camera, Vec3 point, double aspect) const {
        auto p = point - camera.position;
        auto f = camera.forward(), r = camera.right(), u = cross(r, f);
        double depth = dot(p, f);
        if (depth <= 1e-9)
            return std::nullopt;
        return Projected{dot(p, r) * focal / aspect / depth, dot(p, u) * focal / depth, depth};
    }
};
} // namespace sos
