#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>

namespace sos {
namespace {

float &axisComp(Vec3 &v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

/// Exact ray intersection against an upright sphere or capsule (radius > 0, segment >= 0).
std::optional<SweepHit> rayVsInflatedCapsule(std::uint64_t entityId, Vec3 center, double totalRadius,
                                             double totalSeg, Ray ray, double sweepRadius,
                                             double limit) {
    Vec3 o = ray.origin - center;
    Vec3 d = ray.direction;
    std::optional<SweepHit> best;

    auto accept = [&](double t, Vec3 n) {
        if (t >= 0.0 && t <= limit && (!best || t < best->distance)) {
            Vec3 wn = unit(n, {0, 1, 0});
            Vec3 hitCenter = ray.origin + d * float(t);
            best = SweepHit{entityId, hitCenter - wn * float(sweepRadius), wn, t, false};
        }
    };

    auto solveQuad = [&](double a, double halfB, double c, auto onRoot) {
        double disc = halfB * halfB - a * c;
        if (a < 1e-14 || disc < 0.0)
            return;
        double s = std::sqrt(disc);
        onRoot((-halfB - s) / a);
        onRoot((-halfB + s) / a);
    };

    if (totalSeg > 1e-9) {
        solveQuad(d.x * d.x + d.z * d.z, o.x * d.x + o.z * d.z,
                  o.x * o.x + o.z * o.z - totalRadius * totalRadius, [&](double t) {
                      Vec3 p = o + d * float(t);
                      if (std::abs(p.y) <= totalSeg)
                          accept(t, {p.x, 0.0, p.z});
                  });
    }
    for (int side : {-1, 1}) {
        Vec3 local = o - Vec3{0.0f, float(side * totalSeg), 0.0f};
        solveQuad(1.0, dot(local, d), dot(local, local) - totalRadius * totalRadius, [&](double t) {
            Vec3 p = local + d * float(t);
            if (totalSeg <= 1e-9 || side * p.y >= 0.0)
                accept(t, p);
        });
        if (totalSeg <= 1e-9)
            break;
    }
    return best;
}

/// Exact analytical sweep of a sphere against an OBB (Minkowski sum: 6 faces + 12 edges + 8 corners).
std::optional<SweepHit> sphereVsObb(std::uint64_t entityId, const RigidBody &box, Ray ray,
                                    double radius, double limit) {
    // 1. Check initial overlap at t = 0
    RigidBody probe;
    probe.shape = Shape::Sphere;
    probe.position = ray.origin;
    probe.radius = radius;
    if (auto init = CollisionWorld::pair(probe, box)) {
        return SweepHit{entityId, ray.origin - init->normal * float(radius), init->normal, 0.0,
                        true};
    }

    bool aligned = box.isAxisAligned();
    Vec3 u0{1, 0, 0}, u1{0, 1, 0}, u2{0, 0, 1};
    Vec3 o = ray.origin - box.position;
    Vec3 d = ray.direction;
    if (!aligned) {
        const glm::mat3 m = glm::mat3_cast(glm::normalize(box.orientation));
        u0 = m[0];
        u1 = m[1];
        u2 = m[2];
        o = {dot(o, u0), dot(o, u1), dot(o, u2)};
        d = {dot(d, u0), dot(d, u1), dot(d, u2)};
    }
    Vec3 h = box.half;

    // Quick AABB rejection on inflated box [-(h+r), +(h+r)]
    {
        double lo = -INFINITY, hi = INFINITY;
        for (int a = 0; a < 3; ++a) {
            double ext = axisComp(h, a) + radius;
            double da = axisComp(d, a), oa = axisComp(o, a);
            if (std::abs(da) < 1e-12) {
                if (std::abs(oa) > ext)
                    return {};
            } else {
                double t1 = (-ext - oa) / da, t2 = (ext - oa) / da;
                if (t1 > t2)
                    std::swap(t1, t2);
                lo = std::max(lo, t1);
                hi = std::min(hi, t2);
                if (lo > hi)
                    return {};
            }
        }
        if (hi < 0.0 || lo > limit)
            return {};
    }

    double bestT = limit + 1.0;
    Vec3 bestLocalN{0, 1, 0};
    auto consider = [&](double t, Vec3 localN) {
        if (t >= 0.0 && t <= limit && t < bestT) {
            bestT = t;
            bestLocalN = unit(localN, {0, 1, 0});
        }
    };

    // 2. 6 inflated face slabs
    for (int a = 0; a < 3; ++a) {
        int b = (a + 1) % 3, c = (a + 2) % 3;
        double da = axisComp(d, a), oa = axisComp(o, a), ha = axisComp(h, a);
        for (double s : {-1.0, 1.0}) {
            if (s * da >= -1e-12)
                continue;
            double t = (s * (ha + radius) - oa) / da;
            if (t < 0.0 || t >= bestT || t > limit)
                continue;
            Vec3 p = o + d * float(t);
            if (std::abs(axisComp(p, b)) <= axisComp(h, b) &&
                std::abs(axisComp(p, c)) <= axisComp(h, c)) {
                Vec3 n{};
                axisComp(n, a) = float(s);
                consider(t, n);
            }
        }
    }

    // 3. 12 rounded edge cylinders of radius `radius`
    for (int k = 0; k < 3; ++k) {
        int i = (k + 1) % 3, j = (k + 2) % 3;
        double di = axisComp(d, i), dj = axisComp(d, j);
        double A = di * di + dj * dj;
        if (A < 1e-14)
            continue;
        for (double si : {-1.0, 1.0}) {
            for (double sj : {-1.0, 1.0}) {
                double ci = si * axisComp(h, i), cj = sj * axisComp(h, j);
                double oi = axisComp(o, i) - ci, oj = axisComp(o, j) - cj;
                double halfB = oi * di + oj * dj;
                double C = oi * oi + oj * oj - radius * radius;
                double disc = halfB * halfB - A * C;
                if (disc < 0.0)
                    continue;
                double t = (-halfB - std::sqrt(disc)) / A;
                if (t < 0.0 || t >= bestT || t > limit)
                    continue;
                Vec3 p = o + d * float(t);
                if (std::abs(axisComp(p, k)) <= axisComp(h, k)) {
                    Vec3 n{};
                    axisComp(n, i) = axisComp(p, i) - float(ci);
                    axisComp(n, j) = axisComp(p, j) - float(cj);
                    consider(t, n);
                }
            }
        }
    }

    // 4. 8 corner spheres of radius `radius`
    for (double sx : {-1.0, 1.0}) {
        for (double sy : {-1.0, 1.0}) {
            for (double sz : {-1.0, 1.0}) {
                Vec3 corner{sx * h.x, sy * h.y, sz * h.z};
                Vec3 oc = o - corner;
                double halfB = dot(oc, d);
                double C = dot(oc, oc) - radius * radius;
                double disc = halfB * halfB - C;
                if (disc < 0.0)
                    continue;
                double t = -halfB - std::sqrt(disc);
                if (t >= 0.0 && t < bestT && t <= limit)
                    consider(t, (o + d * float(t)) - corner);
            }
        }
    }

    if (bestT > limit)
        return {};
    Vec3 worldN = aligned ? bestLocalN : unit(u0 * bestLocalN.x + u1 * bestLocalN.y + u2 * bestLocalN.z);
    Vec3 hitCenter = ray.origin + ray.direction * float(bestT);
    return SweepHit{entityId, hitCenter - worldN * float(radius), worldN, bestT, false};
}

/// Exact distance from a vertical capsule (at `center`) to an OBB (negative or 0 if overlapping).
double capsuleObbDistance(Vec3 capCenter, double radius, double halfSeg, const RigidBody &box,
                          Vec3 &outNormal) {
    RigidBody probe;
    probe.shape = Shape::Capsule;
    probe.position = capCenter;
    probe.radius = radius;
    probe.segment = halfSeg;
    if (auto hit = CollisionWorld::pair(probe, box)) {
        outNormal = hit->normal;
        return -hit->depth;
    }

    bool aligned = box.isAxisAligned();
    Vec3 u0{1, 0, 0}, u1{0, 1, 0}, u2{0, 0, 1};
    auto toLocal = [&](Vec3 v) -> Vec3 {
        if (aligned)
            return v;
        return {dot(v, u0), dot(v, u1), dot(v, u2)};
    };
    if (!aligned) {
        const glm::mat3 m = glm::mat3_cast(glm::normalize(box.orientation));
        u0 = m[0];
        u1 = m[1];
        u2 = m[2];
    }

    Vec3 delta = capCenter - box.position;
    Vec3 l0 = toLocal(delta - Vec3{0, halfSeg, 0});
    Vec3 l1 = toLocal(delta + Vec3{0, halfSeg, 0});
    Vec3 d = l1 - l0;
    Vec3 h = box.half;

    // Sample breakpoints + segment endpoints for exact closest point distance
    double ts[8];
    int n = 0;
    ts[n++] = 0.0;
    ts[n++] = 1.0;
    auto addBreak = [&](double o, double v, double e) {
        if (std::abs(v) < 1e-12)
            return;
        for (double s : {-e, e}) {
            double t = (s - o) / v;
            if (t > 0.0 && t < 1.0)
                ts[n++] = t;
        }
    };
    addBreak(l0.x, d.x, h.x);
    addBreak(l0.y, d.y, h.y);
    addBreak(l0.z, d.z, h.z);
    std::sort(ts, ts + n);

    double bestD2 = INFINITY;
    Vec3 bestOff{0, 1, 0};
    auto eval = [&](double t) {
        Vec3 p = l0 + d * float(t);
        Vec3 clamped{std::clamp(p.x, -h.x, h.x), std::clamp(p.y, -h.y, h.y),
                     std::clamp(p.z, -h.z, h.z)};
        Vec3 off = p - clamped;
        double d2 = dot(off, off);
        if (d2 < bestD2) {
            bestD2 = d2;
            bestOff = off;
        }
    };
    for (int i = 0; i < n; ++i)
        eval(ts[i]);
    for (int i = 0; i + 1 < n; ++i) {
        double a = ts[i], b = ts[i + 1];
        if (b - a < 1e-12)
            continue;
        Vec3 mid = l0 + d * float(0.5 * (a + b));
        double qa = 0.0, qb = 0.0;
        auto accum = [&](double o, double v, double m, double e) {
            if (m > e) {
                qa += v * v;
                qb += (o - e) * v;
            } else if (m < -e) {
                qa += v * v;
                qb += (o + e) * v;
            }
        };
        accum(l0.x, d.x, mid.x, h.x);
        accum(l0.y, d.y, mid.y, h.y);
        accum(l0.z, d.z, mid.z, h.z);
        if (qa > 1e-14)
            eval(std::clamp(-qb / qa, a, b));
    }
    double dist = std::sqrt(bestD2) - radius;
    Vec3 localN = unit(bestOff, {0, 1, 0});
    outNormal = aligned ? localN : unit(u0 * localN.x + u1 * localN.y + u2 * localN.z, {0, 1, 0});
    return dist;
}

/// Conservative advancement for upright capsule vs OBB (zero tunneling even on razor-thin walls).
std::optional<SweepHit> capsuleVsObb(std::uint64_t entityId, const RigidBody &box, Vec3 origin,
                                     double radius, double halfSeg, Vec3 dir, double limit) {
    Vec3 n{0, 1, 0};
    double d0 = capsuleObbDistance(origin, radius, halfSeg, box, n);
    if (d0 <= 0.0)
        return SweepHit{entityId, origin - n * float(radius), n, 0.0, true};

    double t = 0.0;
    for (int iter = 0; iter < 48; ++iter) {
        Vec3 pos = origin + dir * float(t);
        double dist = capsuleObbDistance(pos, radius, halfSeg, box, n);
        if (dist <= 1e-4) {
            Vec3 hitPos = origin + dir * float(t);
            return SweepHit{entityId, hitPos - n * float(radius), n, t, false};
        }
        t += dist;
        if (t > limit)
            return {};
    }
    return {};
}

/// SDF sphere-tracing against streamed Marching Cubes terrain.
std::optional<SweepHit> sweepTerrainSdf(const CollisionWorld &world, Vec3 origin, double radius,
                                        double halfSeg, Vec3 dir, double limit) {
    auto sampleSdf = [&](Vec3 p) -> std::optional<double> {
        auto f = world.field(p);
        if (!f)
            return {};
        double best = *f;
        if (halfSeg > 1e-6) {
            if (auto hi = world.field(p + Vec3{0, halfSeg, 0}))
                best = std::min(best, *hi);
            if (auto lo = world.field(p - Vec3{0, halfSeg, 0}))
                best = std::min(best, *lo);
        }
        return best - radius;
    };

    auto gradient = [&](Vec3 p) -> Vec3 {
        constexpr double e = 0.04;
        auto fx1 = world.field(p + Vec3{e, 0, 0}), fx0 = world.field(p - Vec3{e, 0, 0});
        auto fy1 = world.field(p + Vec3{0, e, 0}), fy0 = world.field(p - Vec3{0, e, 0});
        auto fz1 = world.field(p + Vec3{0, 0, e}), fz0 = world.field(p - Vec3{0, 0, e});
        double gx = (fx1 && fx0) ? (*fx1 - *fx0) : 0.0;
        double gy = (fy1 && fy0) ? (*fy1 - *fy0) : 1.0;
        double gz = (fz1 && fz0) ? (*fz1 - *fz0) : 0.0;
        return unit({gx, gy, gz}, {0, 1, 0});
    };

    auto f0 = sampleSdf(origin);
    if (f0 && *f0 <= 0.0) {
        Vec3 n = gradient(origin);
        return SweepHit{0, origin - n * float(radius), n, 0.0, true};
    }

    double t = 0.0;
    for (int step = 0; step < 128 && t <= limit; ++step) {
        Vec3 p = origin + dir * float(t);
        auto sd = sampleSdf(p);
        if (!sd) {
            t += 0.5;
            continue;
        }
        if (*sd <= 1e-3) {
            Vec3 n = gradient(p);
            return SweepHit{0, p - n * float(radius), n, t, false};
        }
        double nextT = std::min(limit + 1e-4, t + std::max(0.05, *sd * 0.85));
        if (nextT <= limit) {
            auto sdNext = sampleSdf(origin + dir * float(nextT));
            if (sdNext && *sdNext <= 0.0) {
                // Binary refine crossing in [t, nextT]
                double lo = t, hi = nextT;
                for (int b = 0; b < 10; ++b) {
                    double mid = 0.5 * (lo + hi);
                    auto sm = sampleSdf(origin + dir * float(mid));
                    if (sm && *sm <= 0.0)
                        hi = mid;
                    else
                        lo = mid;
                }
                Vec3 hitC = origin + dir * float(hi);
                Vec3 n = gradient(hitC);
                return SweepHit{0, hitC - n * float(radius), n, hi, false};
            }
        }
        t = nextT;
    }
    return {};
}

} // namespace

std::optional<SweepHit> PhysicsEngine::sphereCast(const Scene &s, Ray ray, double radius,
                                                  double maxDistance, const Entity *ignore,
                                                  bool triggers, std::uint32_t layerMask) const {
    if (!std::isfinite(maxDistance) || maxDistance < 0.0 || !std::isfinite(radius) ||
        radius < 0.0 || !std::isfinite(length(ray.origin)) ||
        !std::isfinite(length(ray.direction)) || length(ray.direction) < 1e-10)
        return {};
    if (radius <= 1e-9) {
        if (auto r = raycast(s, ray, maxDistance, ignore, triggers, layerMask))
            return SweepHit{r->entity, r->point, r->normal, r->distance, false};
        return {};
    }
    ray.direction = unit(ray.direction);
    double limit = maxDistance;
    std::optional<SweepHit> best;

    auto accept = [&](std::optional<SweepHit> hit) {
        if (hit && hit->distance <= limit && (!best || hit->distance < best->distance)) {
            best = hit;
            limit = hit->distance;
        }
    };

    for (const auto &e : s.entities()) {
        const auto *col = e.tryGet<ColliderComponent>();
        if (!e.active() || (ignore && e == *ignore) || !col)
            continue;
        if ((col->layer & layerMask) == 0u)
            continue;
        if (!triggers && col->isTrigger)
            continue;
        RigidBody b = e.shape();
        if (b.shape == Shape::Box) {
            accept(sphereVsObb(e.uuid(), b, ray, radius, limit));
        } else {
            RigidBody probe;
            probe.shape = Shape::Sphere;
            probe.position = ray.origin;
            probe.radius = radius;
            if (auto init = CollisionWorld::pair(probe, b)) {
                accept(SweepHit{e.uuid(), ray.origin - init->normal * float(radius), init->normal,
                                0.0, true});
            } else {
                double seg = b.shape == Shape::Capsule ? b.segment : 0.0;
                accept(rayVsInflatedCapsule(e.uuid(), b.position, b.radius + radius, seg, ray,
                                            radius, limit));
            }
        }
        if (best && best->startedInside)
            return best;
    }

    if (s.procedural && (layerMask & (PhysicsLayer::Default | PhysicsLayer::World)) != 0u)
        accept(sweepTerrainSdf(collision, ray.origin, radius, 0.0, ray.direction, limit));

    return best;
}

std::optional<SweepHit> PhysicsEngine::capsuleCast(const Scene &s, Vec3 center, double radius,
                                                   double halfSegment, Vec3 direction,
                                                   double maxDistance, const Entity *ignore,
                                                   bool triggers, std::uint32_t layerMask) const {
    if (halfSegment <= 1e-9)
        return sphereCast(s, {center, direction}, radius, maxDistance, ignore, triggers, layerMask);
    if (!std::isfinite(maxDistance) || maxDistance < 0.0 || !std::isfinite(radius) ||
        radius <= 0.0 || !std::isfinite(length(center)) || !std::isfinite(length(direction)) ||
        length(direction) < 1e-10)
        return {};

    Vec3 dir = unit(direction);
    double limit = maxDistance;
    std::optional<SweepHit> best;

    auto accept = [&](std::optional<SweepHit> hit) {
        if (hit && hit->distance <= limit && (!best || hit->distance < best->distance)) {
            best = hit;
            limit = hit->distance;
        }
    };

    for (const auto &e : s.entities()) {
        const auto *col = e.tryGet<ColliderComponent>();
        if (!e.active() || (ignore && e == *ignore) || !col)
            continue;
        if ((col->layer & layerMask) == 0u)
            continue;
        if (!triggers && col->isTrigger)
            continue;
        RigidBody b = e.shape();
        if (b.shape == Shape::Box) {
            accept(capsuleVsObb(e.uuid(), b, center, radius, halfSegment, dir, limit));
        } else {
            RigidBody probe;
            probe.shape = Shape::Capsule;
            probe.position = center;
            probe.radius = radius;
            probe.segment = halfSegment;
            if (auto init = CollisionWorld::pair(probe, b)) {
                accept(SweepHit{e.uuid(), center - init->normal * float(radius), init->normal, 0.0,
                                true});
            } else {
                double seg = b.shape == Shape::Capsule ? b.segment : 0.0;
                accept(rayVsInflatedCapsule(e.uuid(), b.position, b.radius + radius,
                                            seg + halfSegment, {center, dir}, radius, limit));
            }
        }
        if (best && best->startedInside)
            return best;
    }

    if (s.procedural && (layerMask & (PhysicsLayer::Default | PhysicsLayer::World)) != 0u)
        accept(sweepTerrainSdf(collision, center, radius, halfSegment, dir, limit));

    return best;
}

std::vector<Entity> PhysicsEngine::overlapSphere(const Scene &s, Vec3 center, double radius,
                                                 const Entity *ignore, bool triggers,
                                                 std::uint32_t layerMask) const {
    std::vector<Entity> hits;
    if (!std::isfinite(radius) || radius < 0.0)
        return hits;
    RigidBody probe;
    probe.shape = Shape::Sphere;
    probe.position = center;
    probe.radius = radius;
    for (const auto &e : s.entities()) {
        const auto *col = e.tryGet<ColliderComponent>();
        if (!e.active() || (ignore && e == *ignore) || !col)
            continue;
        if ((col->layer & layerMask) == 0u)
            continue;
        if (!triggers && col->isTrigger)
            continue;
        if (CollisionWorld::pair(probe, e.shape()))
            hits.push_back(e);
    }
    return hits;
}

std::vector<Entity> PhysicsEngine::overlapBox(const Scene &s, Vec3 center, Vec3 half,
                                              Quat orientation, const Entity *ignore,
                                              bool triggers, std::uint32_t layerMask) const {
    std::vector<Entity> hits;
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z) ||
        !std::isfinite(half.x) || !std::isfinite(half.y) || !std::isfinite(half.z) ||
        half.x < 0.0 || half.y < 0.0 || half.z < 0.0)
        return hits;
    RigidBody probe;
    probe.shape = Shape::Box;
    probe.position = center;
    probe.half = half;
    probe.orientation = glm::normalize(orientation);
    for (const auto &e : s.entities()) {
        const auto *col = e.tryGet<ColliderComponent>();
        if (!e.active() || (ignore && e == *ignore) || !col)
            continue;
        if ((col->layer & layerMask) == 0u)
            continue;
        if (!triggers && col->isTrigger)
            continue;
        if (CollisionWorld::pair(probe, e.shape()))
            hits.push_back(e);
    }
    return hits;
}

} // namespace sos
