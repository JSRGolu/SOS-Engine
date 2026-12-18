#include "physics/Solver.hpp"
namespace sos {
void Solver::resolve(RigidBody &a, RigidBody *b, Contact c) {
    double wa = a.inverseMass, wb = b ? b->inverseMass : 0, total = wa + wb;
    if (total <= 0) {
        return;
    }
    Vec3 v = a.velocity - (b ? b->velocity : Vec3{});
    const float speed = dot(v, c.normal);
    // Divide by combined inverse mass so the equal and opposite impulses conserve momentum.
    const float bounce =
        speed < -1.5f ? float(std::min(a.restitution, b ? b->restitution : a.restitution)) : 0.f;
    const float impulse = std::max(0.f, -(1.f + bounce) * speed / float(total));
    const Vec3 tangent = v - c.normal * speed;
    const float friction = float(std::min(double(length(tangent)) / total,
                                          double(impulse) * std::sqrt(a.friction * (b ? b->friction : a.friction))));
    const Vec3 kick = c.normal * impulse - unit(tangent, {}) * friction;
    const Vec3 correction = c.normal * float(0.85 * std::max(0.0, c.depth - 0.0005) / total);
    a.position += correction * float(wa);
    a.velocity += kick * float(wa);
    if (b) {
        b->position += correction * float(-wb);
        b->velocity += kick * float(-wb);
    }
    if (c.normal.y > .62 && speed < .5) {
        a.grounded = true;
    }
    if (b && c.normal.y < -.62 && speed < .5) {
        b->grounded = true;
    }
}
} // namespace sos
