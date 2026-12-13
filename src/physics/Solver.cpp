#include "physics/Solver.hpp"
namespace sos {
void Solver::resolve(RigidBody &a, RigidBody *b, Contact c) {
    double wa = a.inverseMass, wb = b ? b->inverseMass : 0, total = wa + wb;
    if (total <= 0) {
        return;
    }
    Vec3 v = a.velocity - (b ? b->velocity : Vec3{});
    double speed = dot(v, c.normal);
    // Divide by combined inverse mass so the equal and opposite impulses conserve momentum.
    double bounce = speed < -1.5 ? std::min(a.restitution, b ? b->restitution : a.restitution) : 0;
    double impulse = std::max(0., -(1 + bounce) * speed / total);
    Vec3 tangent = v - c.normal * speed;
    double friction = std::min(length(tangent) / total,
                               impulse * std::sqrt(a.friction * (b ? b->friction : a.friction)));
    Vec3 kick = c.normal * impulse - unit(tangent, {}) * friction;
    Vec3 correction = c.normal * (.85 * std::max(0., c.depth - .0005) / total);
    a.position += correction * wa;
    a.velocity += kick * wa;
    if (b) {
        b->position += correction * (-wb);
        b->velocity += kick * (-wb);
    }
    if (c.normal.y > .62 && speed < .5) {
        a.grounded = true;
    }
    if (b && c.normal.y < -.62 && speed < .5) {
        b->grounded = true;
    }
}
} // namespace sos
