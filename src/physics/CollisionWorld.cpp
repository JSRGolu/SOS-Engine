#include "physics/CollisionWorld.hpp"
#include <array>

namespace sos {
namespace {

std::optional<Contact> boxContact(Vec3 delta, Vec3 ext, double radius) {
    Vec3 offset =
        delta - Vec3{std::clamp(delta.x, -ext.x, ext.x), std::clamp(delta.y, -ext.y, ext.y),
                     std::clamp(delta.z, -ext.z, ext.z)};
    double d = length(offset);
    if (d > 0) {
        if (d >= radius)
            return {};
        return Contact{offset * float(1.0 / d), radius - d};
    }
    Vec3 gap{ext.x - std::abs(delta.x), ext.y - std::abs(delta.y), ext.z - std::abs(delta.z)};
    if (gap.y <= gap.x && gap.y <= gap.z)
        return Contact{{0, std::copysign(1., delta.y), 0}, gap.y + radius};
    if (gap.x <= gap.z)
        return Contact{{std::copysign(1., delta.x), 0, 0}, gap.x + radius};
    return Contact{{0, 0, std::copysign(1., delta.z)}, gap.z + radius};
}

double pointAabbDistSq(Vec3 p, Vec3 ext) {
    double dx = std::max(0.0, double(std::abs(p.x) - ext.x));
    double dy = std::max(0.0, double(std::abs(p.y) - ext.y));
    double dz = std::max(0.0, double(std::abs(p.z) - ext.z));
    return dx * dx + dy * dy + dz * dz;
}

/// Exact closest point on segment L0..L1 to axis-aligned box [-ext, +ext].
/// Uses exact slab intersection when overlapping and exact piecewise-quadratic minimization outside.
Vec3 closestSegmentPointToAabb(Vec3 l0, Vec3 l1, Vec3 ext) {
    Vec3 d = l1 - l0;
    // Check if segment intersects AABB.
    double lo = 0.0, hi = 1.0;
    auto clipAxis = [&](double o, double v, double e) {
        if (std::abs(v) < 1e-12)
            return std::abs(o) <= e;
        double t1 = (-e - o) / v;
        double t2 = (e - o) / v;
        if (t1 > t2)
            std::swap(t1, t2);
        lo = std::max(lo, t1);
        hi = std::min(hi, t2);
        return lo <= hi;
    };
    if (clipAxis(l0.x, d.x, ext.x) && clipAxis(l0.y, d.y, ext.y) && clipAxis(l0.z, d.z, ext.z)) {
        // Segment enters the box: return the interior point with deepest penetration (endpoints or mid).
        double candidates[3] = {lo, hi, 0.5 * (lo + hi)};
        Vec3 bestP = l0 + d * float(candidates[2]);
        double bestDepth = -1.0;
        for (double t : candidates) {
            Vec3 p = l0 + d * float(t);
            double depth = std::min({ext.x - std::abs(p.x), ext.y - std::abs(p.y),
                                     ext.z - std::abs(p.z)});
            if (depth > bestDepth) {
                bestDepth = depth;
                bestP = p;
            }
        }
        return bestP;
    }

    // Collect all slab crossing breakpoints in [0, 1] (at most 8 values).
    double ts[8];
    int n = 0;
    ts[n++] = 0.0;
    ts[n++] = 1.0;
    auto addBreak = [&](double o, double v, double e) {
        if (std::abs(v) < 1e-12)
            return;
        for (double side : {-e, e}) {
            double t = (side - o) / v;
            if (t > 0.0 && t < 1.0)
                ts[n++] = t;
        }
    };
    addBreak(l0.x, d.x, ext.x);
    addBreak(l0.y, d.y, ext.y);
    addBreak(l0.z, d.z, ext.z);
    std::sort(ts, ts + n);

    double bestT = 0.0;
    double bestD2 = pointAabbDistSq(l0, ext);
    auto testT = [&](double t) {
        double d2 = pointAabbDistSq(l0 + d * float(t), ext);
        if (d2 < bestD2) {
            bestD2 = d2;
            bestT = t;
        }
    };
    testT(1.0);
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
        accum(l0.x, d.x, mid.x, ext.x);
        accum(l0.y, d.y, mid.y, ext.y);
        accum(l0.z, d.z, mid.z, ext.z);
        if (qa > 1e-14) {
            double tMin = std::clamp(-qb / qa, a, b);
            testT(tMin);
        }
        testT(a);
        testT(b);
    }
    return l0 + d * float(bestT);
}

/// Exact 15-axis Separating Axis Theorem for two 3D oriented boxes (normal points B -> A).
std::optional<Contact> obbPair(const RigidBody &a, const RigidBody &b) {
    const glm::mat3 ma = glm::mat3_cast(glm::normalize(a.orientation));
    const glm::mat3 mb = glm::mat3_cast(glm::normalize(b.orientation));
    const Vec3 ax[3] = {ma[0], ma[1], ma[2]};
    const Vec3 bx[3] = {mb[0], mb[1], mb[2]};
    const double ha[3] = {a.half.x, a.half.y, a.half.z};
    const double hb[3] = {b.half.x, b.half.y, b.half.z};

    Vec3 delta = a.position - b.position;
    double R[3][3], absR[3][3];
    constexpr double kEps = 1e-6;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            R[i][j] = dot(ax[i], bx[j]);
            absR[i][j] = std::abs(R[i][j]) + kEps;
        }
    }

    double minDepth = INFINITY;
    double bestScore = INFINITY;
    Vec3 bestAxis{0, 1, 0};

    auto tryAxis = [&](Vec3 axis, double projDelta, double rA, double rB, double bias) -> bool {
        double overlap = (rA + rB) - std::abs(projDelta);
        if (!(overlap > 0.0) || !std::isfinite(overlap))
            return false;
        double score = overlap * bias;
        if (score < bestScore) {
            bestScore = score;
            minDepth = overlap;
            bestAxis = projDelta < 0.0 ? axis * (-1.0f) : axis;
        }
        return true;
    };

    // 3 face axes of A
    double tA[3] = {dot(delta, ax[0]), dot(delta, ax[1]), dot(delta, ax[2])};
    for (int i = 0; i < 3; ++i) {
        double rB = hb[0] * absR[i][0] + hb[1] * absR[i][1] + hb[2] * absR[i][2];
        if (!tryAxis(ax[i], tA[i], ha[i], rB, 0.98))
            return {};
    }

    // 3 face axes of B
    for (int j = 0; j < 3; ++j) {
        double rA = ha[0] * absR[0][j] + ha[1] * absR[1][j] + ha[2] * absR[2][j];
        double proj = dot(delta, bx[j]);
        if (!tryAxis(bx[j], proj, rA, hb[j], 0.98))
            return {};
    }

    // 9 edge-edge cross axes A[i] x B[j]
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            Vec3 axis = cross(ax[i], bx[j]);
            double len2 = dot(axis, axis);
            if (len2 < 1e-8)
                continue;
            double invLen = 1.0 / std::sqrt(len2);
            Vec3 n = axis * float(invLen);
            double rA = ha[0] * std::abs(dot(n, ax[0])) + ha[1] * std::abs(dot(n, ax[1])) +
                        ha[2] * std::abs(dot(n, ax[2]));
            double rB = hb[0] * std::abs(dot(n, bx[0])) + hb[1] * std::abs(dot(n, bx[1])) +
                        hb[2] * std::abs(dot(n, bx[2]));
            if (!tryAxis(n, dot(delta, n), rA, rB, 1.0))
                return {};
        }
    }

    if (!std::isfinite(minDepth))
        return {};
    return Contact{unit(bestAxis, {0, 1, 0}), minDepth};
}

} // namespace

CollisionWorld::CollisionWorld(WorldState &w) : world(w) {
    for (auto &c : w.residents())
        rebuild(c);
    connections.push_back(w.loaded.observe([this](const OnChunkLoaded &e) {
        if (e.chunk.dirtyPhysics)
            rebuild(e.chunk);
    }));
    connections.push_back(
        w.unloaded.observe([this](const OnChunkUnloaded &e) { statics.erase(e.coord); }));
}

void CollisionWorld::rebuild(const ChunkData &chunk) {
    auto &boxes = statics[chunk.coord];
    boxes = chunk.structures;
    for (auto plant : chunk.plants) {
        boxes.push_back(
            {plant.base + Vec3{0, plant.height * .3, 0}, {.13, plant.height * .3, .13}});
    }
}

bool CollisionWorld::resident(Vec3 p) const { return world.find(locate(p.x, p.z)) != nullptr; }

std::optional<double> CollisionWorld::field(Vec3 p) const {
    if (!std::isfinite(p.y))
        return {};
    Coord coord = locate(p.x, p.z);
    auto c = world.find(coord);
    if (!c)
        return {};
    p = p - origin(coord);
    double x = p.x / Step, z = p.z / Step, y = (p.y - Bottom) / Step;
    const double level = std::clamp(y, 0., double(Levels));
    const int i = std::min(int(x), Cells - 1), j = std::min(int(level), Levels - 1),
              k = std::min(int(z), Cells - 1);
    const std::array<double, 3> fraction{x - i, level - j, z - k};
    std::array<int, 3> axes{0, 1, 2};
    std::sort(axes.begin(), axes.end(), [&](int a, int b) { return fraction[a] > fraction[b]; });
    const int first = 1 << axes[0], second = first | (1 << axes[1]);
    auto corner = [&](int bits) {
        return c->sample(i + (bits & 1), j + ((bits >> 1) & 1), k + ((bits >> 2) & 1));
    };
    const double high = fraction[axes[0]], middle = fraction[axes[1]], low = fraction[axes[2]];
    return (1 - high) * corner(0) + (high - middle) * corner(first) +
           (middle - low) * corner(second) + low * corner(7) + (y - level) * Step;
}

std::optional<Contact> CollisionWorld::pair(const RigidBody &a, const RigidBody &b) {
    Vec3 delta = a.position - b.position;
    if (b.shape == Shape::Box) {
        if (a.shape == Shape::Box) {
            if (a.isAxisAligned() && b.isAxisAligned())
                return boxContact(delta, a.half + b.half, 0);
            return obbPair(a, b);
        }
        // Sphere or upright Capsule vs Box/OBB
        if (b.isAxisAligned())
            return boxContact(delta, b.half + Vec3{0, a.segment, 0}, a.radius);
        const glm::mat3 mb = glm::mat3_cast(glm::normalize(b.orientation));
        const Vec3 &u0 = mb[0], &u1 = mb[1], &u2 = mb[2];
        auto toLocal = [&](Vec3 v) -> Vec3 { return {dot(v, u0), dot(v, u1), dot(v, u2)}; };
        auto toWorld = [&](Vec3 v) -> Vec3 { return u0 * v.x + u1 * v.y + u2 * v.z; };
        Vec3 localPoint;
        if (a.shape == Shape::Capsule && a.segment > 1e-9) {
            Vec3 l0 = toLocal(delta - Vec3{0, a.segment, 0});
            Vec3 l1 = toLocal(delta + Vec3{0, a.segment, 0});
            localPoint = closestSegmentPointToAabb(l0, l1, b.half);
        } else {
            localPoint = toLocal(delta);
        }
        auto hit = boxContact(localPoint, b.half, a.radius);
        if (hit)
            hit->normal = unit(toWorld(hit->normal), {0, 1, 0});
        return hit;
    }
    if (a.shape == Shape::Box) {
        auto hit = pair(b, a);
        if (hit)
            hit->normal = hit->normal * (-1.0f);
        return hit;
    }
    float span = float(a.segment + b.segment);
    delta.y -= std::clamp(delta.y, -span, span);
    double depth = a.radius + b.radius - length(delta);
    if (depth <= 0)
        return {};
    return Contact{unit(delta, {1, 0, 0}), depth};
}

std::optional<Contact> CollisionWorld::deepest(const RigidBody &b) const {
    std::optional<Contact> best;
    auto consider = [&](std::optional<Contact> hit) {
        if (hit && (!best || hit->depth > best->depth))
            best = hit;
    };
    auto probe = [&](Vec3 p, double r) {
        auto f = field(p);
        if (!f || *f > r * 5 + .1)
            return;
        constexpr double e = .035;
        auto derivative = [&](Vec3 axis) {
            auto plus = field(p + axis), minus = field(p - axis);
            if (plus && minus)
                return (*plus - *minus) / (2 * e);
            return plus ? (*plus - *f) / e : minus ? (*f - *minus) / e : 0.;
        };
        Vec3 grad{derivative({e, 0, 0}), derivative({0, e, 0}), derivative({0, 0, e})};
        double depth = r - *f / std::max(0.25, double(length(grad)));
        if (depth > 0)
            consider(Contact{unit(grad), depth});
    };
    if (b.shape == Shape::Box) {
        bool aligned = b.isAxisAligned();
        for (int x = -1; x <= 1; ++x) {
            for (int z = -1; z <= 1; ++z) {
                for (int y = -1; y <= 1; ++y) {
                    if (x || y || z) {
                        Vec3 off{x * b.half.x, y * b.half.y, z * b.half.z};
                        if (!aligned)
                            off = rotateVec(b.orientation, off);
                        probe(b.position + off, 0);
                    }
                }
            }
        }
    } else {
        probe(b.position, b.radius);
        if (b.segment) {
            probe(b.position + Vec3{0, b.segment, 0}, b.radius);
            probe(b.position - Vec3{0, b.segment, 0}, b.radius);
        }
    }
    Vec3 e = b.extent();
    Coord low = locate(b.position.x - e.x, b.position.z - e.z),
          high = locate(b.position.x + e.x, b.position.z + e.z);
    for (auto z = low.z; z <= high.z; ++z) {
        for (auto x = low.x; x <= high.x; ++x) {
            Coord coord{x, z};
            auto tile = statics.find(coord);
            if (tile == statics.end())
                continue;
            auto check = [&](Box box) {
                RigidBody fixed;
                fixed.shape = Shape::Box;
                fixed.half = box.half;
                fixed.position = origin(coord) + box.center;
                if (std::abs(fixed.position.x - b.position.x) <= e.x + box.half.x &&
                    std::abs(fixed.position.z - b.position.z) <= e.z + box.half.z) {
                    consider(pair(b, fixed));
                }
            };
            for (const auto &box : tile->second)
                check(box);
        }
    }
    return best;
}

} // namespace sos
