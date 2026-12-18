#include "scene/Scene.hpp"
namespace sos {
namespace {
/// Entry/exit intersections of analytic solids (including rotated OBBs).
/// Rays starting inside report the exit.
std::optional<RayHit> intersect(std::uint64_t entityId, RigidBody b, Ray ray, double limit) {
    Vec3 o = ray.origin - b.position, d = ray.direction;
    std::optional<RayHit> result;
    auto accept = [&](double t, Vec3 n) {
        if (t >= 0 && t <= limit && (!result || t < result->distance))
            result = RayHit{entityId, ray.origin + d * float(t), unit(n), t};
    };
    if (b.shape == Shape::Box) {
        bool aligned = b.isAxisAligned();
        Vec3 u0{1, 0, 0}, u1{0, 1, 0}, u2{0, 0, 1};
        Vec3 loO = o, loD = d;
        if (!aligned) {
            const glm::mat3 m = glm::mat3_cast(glm::normalize(b.orientation));
            u0 = m[0];
            u1 = m[1];
            u2 = m[2];
            loO = {dot(o, u0), dot(o, u1), dot(o, u2)};
            loD = {dot(d, u0), dot(d, u1), dot(d, u2)};
        }
        double lo = -INFINITY, hi = INFINITY;
        Vec3 enter{}, leave{};
        auto slab = [&](double pos, double dir, double extent, Vec3 axis) {
            if (std::abs(dir) < 1e-12)
                return std::abs(pos) <= extent;
            double a = (-extent - pos) / dir, c = (extent - pos) / dir;
            Vec3 n = axis * (-1.0f), m = axis;
            if (a > c) {
                std::swap(a, c);
                std::swap(n, m);
            }
            if (a > lo) {
                lo = a;
                enter = n;
            }
            if (c < hi) {
                hi = c;
                leave = m;
            }
            return lo <= hi;
        };
        if (slab(loO.x, loD.x, b.half.x, {1, 0, 0}) &&
            slab(loO.y, loD.y, b.half.y, {0, 1, 0}) &&
            slab(loO.z, loD.z, b.half.z, {0, 0, 1})) {
            auto toWorld = [&](Vec3 n) {
                return aligned ? n : (u0 * n.x + u1 * n.y + u2 * n.z);
            };
            accept(lo, toWorld(enter));
            accept(hi, toWorld(leave));
        }
    } else {
        double seg = b.shape == Shape::Capsule ? b.segment : 0;
        auto roots = [&](double a, double halfB, double c, auto test) {
            auto disc = halfB * halfB - a * c;
            if (a < 1e-14 || disc < 0)
                return;
            auto root = std::sqrt(disc);
            test((-halfB - root) / a);
            test((-halfB + root) / a);
        };
        if (seg > 0)
            roots(d.x * d.x + d.z * d.z, o.x * d.x + o.z * d.z,
                  o.x * o.x + o.z * o.z - b.radius * b.radius, [&](double t) {
                      auto p = o + d * float(t);
                      if (std::abs(p.y) <= seg)
                          accept(t, {p.x, 0, p.z});
                  });
        for (int side : {-1, 1}) {
            Vec3 local = o - Vec3{0, float(side * seg), 0};
            roots(1, dot(local, d), dot(local, local) - b.radius * b.radius, [&](double t) {
                auto p = local + d * float(t);
                if (seg == 0 || side * p.y >= 0)
                    accept(t, p);
            });
            if (!seg)
                break;
        }
    }
    return result;
}
} // namespace

std::optional<RayHit> PhysicsEngine::raycast(const Scene &s, Ray ray, double range,
                                             const Entity *ignore, bool triggers,
                                             std::uint32_t layerMask) const {
    if (!std::isfinite(range) || range <= 0 || !std::isfinite(length(ray.origin)) ||
        !std::isfinite(length(ray.direction)) || length(ray.direction) < 1e-10)
        return {};
    ray.direction = unit(ray.direction);
    std::optional<RayHit> best;
    auto consider = [&](std::uint64_t eid, RigidBody b) {
        if (auto hit = intersect(eid, b, ray, range)) {
            best = hit;
            range = hit->distance;
        }
    };
    for (auto &e : s.entities()) {
        if (!e.active() || (ignore && e == *ignore))
            continue;
        if (const auto *col = e.tryGet<ColliderComponent>();
            col && (col->layer & layerMask) != 0u && (triggers || !col->isTrigger))
            consider(e.uuid(), e.shape());
        if (const auto *tc = e.tryGet<TerrainComponent>();
            tc && tc->asset && tc->asset->valid() && (tc->layer & layerMask) != 0u) {
            Vec3 tOrigin = s.worldTransform(e, false).position;
            Ray localRay{ray.origin - tOrigin, ray.direction};
            if (auto hit = tc->asset->raycastLocal(localRay, range)) {
                if (hit->distance < range) {
                    range = hit->distance;
                    best = RayHit{e.uuid(), hit->localPoint + tOrigin, hit->localNormal,
                                  hit->distance};
                }
            }
        }
    }
    if (s.procedural && (layerMask & (PhysicsLayer::Default | PhysicsLayer::World)) != 0u) {
        for (auto &c : s.terrain.residents()) {
            auto base = origin(c.coord);
            RigidBody bounds;
            bounds.shape = Shape::Box;
            bounds.half = {Side * .5, Levels * Step * .5 + 12, Side * .5};
            bounds.position = base + Vec3{Side * .5, Bottom + Levels * Step * .5, Side * .5};
            auto local = ray.origin - bounds.position;
            bool inside = std::abs(local.x) <= bounds.half.x &&
                          std::abs(local.y) <= bounds.half.y && std::abs(local.z) <= bounds.half.z;
            if (!inside && !intersect(0, bounds, ray, range))
                continue;
            const auto &mesh = s.procedural->mesh(c);
            for (size_t i = 0; i + 2 < mesh.size(); i += 3) {
                auto point = [&](size_t j) {
                    auto &v = mesh[i + j];
                    return base + Vec3{v.x, v.y, v.z};
                };
                auto a = point(0), ab = point(1) - a, ac = point(2) - a,
                     p = cross(ray.direction, ac);
                auto det = dot(ab, p);
                if (std::abs(det) < 1e-10)
                    continue;
                auto offset = ray.origin - a;
                double u = dot(offset, p) / det;
                if (u < 0 || u > 1)
                    continue;
                auto q = cross(offset, ab);
                double v = dot(ray.direction, q) / det;
                if (v < 0 || u + v > 1)
                    continue;
                double t = dot(ac, q) / det;
                if (t < 0 || t >= range)
                    continue;
                range = t;
                best = RayHit{0, ray.origin + ray.direction * float(t),
                              unit(cross(ab, ac)) * (det > 0 ? 1.f : -1.f), t};
            }
        }
    }
    return best;
}
} // namespace sos
