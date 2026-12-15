#include "physics/BodyPartition.hpp"
#include "physics/Solver.hpp"
#include "scene/Scene.hpp"

namespace sos {
void Scene::simulate(double dt) {
    std::vector<Entity *> owners;
    std::vector<RigidBody> bodies;
    for (auto &p : objects) {
        auto &e = *p;
        // A script spawned mid-tick must receive onStart before its first contact.
        if (!e.active() || e.hasPendingScript() || (!e.collider && !e.body))
            continue;
        auto b = e.shape();
        if (e.body && b.inverseMass > 0) {
            b.velocity.y -= 9.81 * dt * e.body->gravity;
            auto nextPosition = b.position + b.velocity * dt;
            if (!procedural || physics.collision.resident(nextPosition))
                b.position = nextPosition;
            else
                b.velocity = {};
        }
        if (!e.collider) {
            if (e.body && b.inverseMass > 0) {
                if (e.parentEntity == 0)
                    e.transform.position = b.position;
                e.body->velocity = b.velocity;
            }
            continue;
        }
        owners.push_back(&e);
        bodies.push_back(b);
    }

    struct ActiveTerrain {
        std::uint64_t id = 0;
        const TerrainComponent *comp = nullptr;
        Vec3 origin{};
    };
    std::vector<ActiveTerrain> terrains;
    for (const auto &p : objects) {
        if (p->active() && p->terrain && p->terrain->asset && p->terrain->asset->valid())
            terrains.push_back({p->id, &(*p->terrain), worldTransform(*p, false).position});
    }

    auto collideTerrain = [](const RigidBody &b, const TerrainAsset &t,
                             Vec3 tOrigin) -> std::optional<Contact> {
        auto testSample = [&](Vec3 pt, double pad, std::optional<Contact> &best) {
            double lx = pt.x - tOrigin.x;
            double lz = pt.z - tOrigin.z;
            if (!t.inLocalBounds(lx, lz) || t.isHoleAt(lx, lz))
                return;
            double surfY = tOrigin.y + t.sampleHeight(lx, lz);
            Vec3 n = t.sampleNormal(lx, lz);
            double signedDist = (pt.y - surfY) * std::max(0.25, n.y);
            double pen = pad - signedDist;
            if (pen > 0.0 && (!best || pen > best->depth))
                best = Contact{n, pen};
        };
        std::optional<Contact> best;
        if (b.shape == Shape::Sphere) {
            testSample(b.position, b.radius, best);
        } else if (b.shape == Shape::Capsule) {
            testSample(b.position - Vec3{0, b.segment, 0}, b.radius, best);
            testSample(b.position + Vec3{0, b.segment, 0}, b.radius, best);
        } else {
            Vec3 u0{1, 0, 0}, u1{0, 1, 0}, u2{0, 0, 1};
            if (!b.isAxisAligned())
                b.orientation.toBasis(u0, u1, u2);
            for (int sx : {-1, 1})
                for (int sy : {-1, 1})
                    for (int sz : {-1, 1}) {
                        Vec3 corner = b.position + u0 * (sx * b.half.x) + u1 * (sy * b.half.y) +
                                      u2 * (sz * b.half.z);
                        testSample(corner, 0.0, best);
                    }
            testSample(b.position - u1 * b.half.y, 0.0, best);
        }
        return best;
    };

    Contacts current;
    for (int pass = 0; pass < 4; ++pass) {
        if (procedural)
            for (size_t i = 0; i < bodies.size(); ++i) {
                auto &b = bodies[i];
                if (b.inverseMass && !owners[i]->collider->isTrigger) {
                    if (auto hit = physics.collision.deepest(b)) {
                        Solver::resolve(b, nullptr, *hit);
                        current[{0, owners[i]->id}] = false;
                    }
                }
            }
        if (!terrains.empty())
            for (size_t i = 0; i < bodies.size(); ++i) {
                auto &b = bodies[i];
                if (!b.inverseMass || owners[i]->collider->isTrigger)
                    continue;
                for (const auto &tr : terrains) {
                    if (!tr.comp->collidesWith(*owners[i]->collider))
                        continue;
                    if (auto hit = collideTerrain(b, *tr.comp->asset, tr.origin)) {
                        Solver::resolve(b, nullptr, *hit);
                        current[{std::min(tr.id, owners[i]->id), std::max(tr.id, owners[i]->id)}] =
                            false;
                    }
                }
            }
        for (auto [i, j] : BodyPartition::candidates(bodies)) {
            auto &ea = *owners[i], &eb = *owners[j];
            if (!ea.collider->collidesWith(*eb.collider))
                continue;
            auto &a = bodies[i], &b = bodies[j];
            auto hit = CollisionWorld::pair(a, b);
            if (!hit)
                continue;
            bool isTrig = ea.collider->isTrigger || eb.collider->isTrigger;
            current[{std::min(ea.id, eb.id), std::max(ea.id, eb.id)}] = isTrig;
            if (!isTrig)
                Solver::resolve(a, &b, *hit);
        }
    }

    // Write back simulated state ONLY for dynamic bodies (protects parented static/kinematic OBBs).
    for (size_t i = 0; i < bodies.size(); ++i) {
        auto &e = *owners[i];
        if (e.body && bodies[i].inverseMass > 0) {
            if (e.parentEntity == 0) {
                e.transform.position = bodies[i].position;
            } else if (const Entity *par = find(e.parentEntity)) {
                Mat4 invParent = worldTransform(*par, false).toMat4().inverseAffine();
                e.transform.position = invParent.transformPoint(bodies[i].position);
            }
            e.body->velocity = bodies[i].velocity;
            e.body->grounded = bodies[i].grounded;
        }
    }

    DispatchScope scope(*this);
    const std::uint64_t gen = sceneGeneration;

    enum class ContactPhase { Enter, Stay, Exit };
    auto dispatch = [&](std::uint64_t x, std::uint64_t y, bool trigger, ContactPhase phase) {
        if (sceneGeneration != gen)
            return;
        auto notify = [&](std::uint64_t selfId, std::uint64_t otherId) {
            if (sceneGeneration != gen || selfId == 0)
                return;
            Entity *e = find(selfId);
            if (!e || !e->active())
                return;
            auto sc = e->scripts.size();
            for (size_t k = 0; k < sc; ++k) {
                if (sceneGeneration != gen || !e->active())
                    break;
                Entity *other = otherId ? find(otherId) : nullptr;
                auto &s = *e->scripts[k];
                if (!s.started)
                    continue;
                if (phase == ContactPhase::Enter) {
                    if (trigger) s.onTriggerEnter(other);
                    else s.onCollisionEnter(other);
                } else if (phase == ContactPhase::Stay) {
                    if (trigger) s.onTriggerStay(other);
                    else s.onCollisionStay(other);
                } else {
                    if (trigger) s.onTriggerExit(other);
                    else s.onCollisionExit(other);
                }
            }
        };
        if (phase != ContactPhase::Exit && (!find(y) || (x && !find(x))))
            return;
        notify(x, y);
        notify(y, x);
    };

    // Snapshot previous contacts into a local map so Scene::clear() during callbacks never
    // invalidates iterators or leaves stale pre-clear contacts in `previous`.
    Contacts prevContacts = std::move(previous);
    previous.clear();

    // Enter & Stay callbacks for active contacts
    for (const auto &[pair, trigger] : current) {
        if (sceneGeneration != gen)
            return;
        bool existed = prevContacts.find(pair) != prevContacts.end();
        dispatch(pair.first, pair.second, trigger,
                 existed ? ContactPhase::Stay : ContactPhase::Enter);
    }

    // Exit callbacks for contacts that separated or had an entity destroyed
    for (const auto &[pair, wasTrigger] : prevContacts) {
        if (sceneGeneration != gen)
            return;
        if (current.find(pair) == current.end())
            dispatch(pair.first, pair.second, wasTrigger, ContactPhase::Exit);
    }

    if (sceneGeneration == gen)
        previous.swap(current);
}
} // namespace sos
