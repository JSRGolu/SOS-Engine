#include "physics/PhysicsEngine.hpp"
#include "physics/Solver.hpp"
#include "physics/BodyPartition.hpp"
namespace sos {
PhysicsEngine::PhysicsEngine(WorldState &world) : collision(world) {
    connections.push_back(
        world.regenerated.observe([this](const OnSeedsRegenerated &) { slots.clear(); }));
}
void PhysicsEngine::reset(RigidBody b) {
    slots.clear();
    slots.acquire() = b;
}
bool PhysicsEngine::spawn(RigidBody b) {
    if (!collision.resident(b.position) || slots.size() == 0) {
        return false;
    }
    if (slots.full()) {
        slots.release(1);
    }
    slots.acquire() = b;
    return true;
}
void PhysicsEngine::update(double) {
    for (auto i = slots.size(); i > 1; --i) {
        if (!collision.resident(slots.live()[i - 1].position)) {
            slots.release(i - 1);
        }
    }
}
void PhysicsEngine::fixedUpdate(double dt) {
    auto active = slots.live();
    for (auto &b : active) {
        if (!b.inverseMass || !collision.resident(b.position)) {
            continue;
        }
        b.grounded = false;
        const float fdt = float(dt);
        b.velocity += (b.acceleration + Vec3{0.f, -9.81f, 0.f}) * fdt;
        b.velocity = b.velocity * float(std::exp(-b.damping * dt));
        auto next = b.position + b.velocity * fdt;
        if (collision.resident(next)) {
            b.position = next;
        } else {
            b.velocity = {};
        }
    }
    for (int pass = 0; pass < 4; ++pass) {
        for (auto &b : active) {
            if (b.inverseMass) {
                if (auto hit = collision.deepest(b)) {
                    Solver::resolve(b, nullptr, *hit);
                }
            }
        }
        for (auto [i, j] : BodyPartition::candidates(active)) {
            if (auto hit = CollisionWorld::pair(active[i], active[j])) {
                Solver::resolve(active[i], &active[j], *hit);
            }
        }
    }
}
} // namespace sos
