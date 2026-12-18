#include "physics/BodyPartition.hpp"
#include "physics/Solver.hpp"
#include "scene/Scene.hpp"

namespace sos {
void Scene::simulate(double dt) {
    const float fdt = float(dt);
    std::vector<Entity> owners;
    std::vector<RigidBody> bodies;
    for (auto e : entities()) {
        // A script spawned mid-tick must receive onStart before its first contact.
        auto *col = e.tryGet<ColliderComponent>();
        auto *rb = e.tryGet<RigidBodyComponent>();
        if (!e.active() || e.hasPendingScript() || (!col && !rb))
            continue;
        auto b = e.shape();
        if (rb && b.inverseMass > 0) {
            b.velocity.y -= 9.81f * fdt * float(rb->gravity);
            auto nextPosition = b.position + b.velocity * fdt;
            if (!procedural || physics.collision.resident(nextPosition))
                b.position = nextPosition;
            else
                b.velocity = {};
        }
        if (!col) {
            if (rb && b.inverseMass > 0) {
                if (e.parentId() == 0)
                    e.transform().position = b.position;
                rb->velocity = b.velocity;
            }
            continue;
        }
        owners.push_back(e);
        bodies.push_back(b);
    }

    struct ActiveTerrain {
        std::uint64_t id = 0;
        const TerrainComponent *comp = nullptr;
        Vec3 origin{};
    };
    std::vector<ActiveTerrain> terrains;
    for (const auto &p : entities()) {
        if (const auto *tc = p.tryGet<TerrainComponent>();
            p.active() && tc && tc->asset && tc->asset->valid())
            terrains.push_back({p.uuid(), tc, worldTransform(p, false).position});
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
            double signedDist = (pt.y - surfY) * std::max(0.25, double(n.y));
            double pen = pad - signedDist;
            if (pen > 0.0 && (!best || pen > best->depth))
                best = Contact{n, pen};
        };
        std::optional<Contact> best;
        if (b.shape == Shape::Sphere) {
            testSample(b.position, b.radius, best);
        } else if (b.shape == Shape::Capsule) {
            testSample(b.position - Vec3{0.f, float(b.segment), 0.f}, b.radius, best);
            testSample(b.position + Vec3{0.f, float(b.segment), 0.f}, b.radius, best);
        } else {
            Vec3 u0{1.f, 0.f, 0.f}, u1{0.f, 1.f, 0.f}, u2{0.f, 0.f, 1.f};
            if (!b.isAxisAligned()) {
                const glm::mat3 m = glm::mat3_cast(glm::normalize(b.orientation));
                u0 = m[0];
                u1 = m[1];
                u2 = m[2];
            }
            for (int sx : {-1, 1})
                for (int sy : {-1, 1})
                    for (int sz : {-1, 1}) {
                        Vec3 corner = b.position + u0 * (float(sx) * b.half.x) +
                                      u1 * (float(sy) * b.half.y) +
                                      u2 * (float(sz) * b.half.z);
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
                const auto *col = owners[i].tryGet<ColliderComponent>();
                if (b.inverseMass && col && !col->isTrigger) {
                    if (auto hit = physics.collision.deepest(b)) {
                        Solver::resolve(b, nullptr, *hit);
                        current[{0, owners[i].uuid()}] = false;
                    }
                }
            }
        if (!terrains.empty())
            for (size_t i = 0; i < bodies.size(); ++i) {
                auto &b = bodies[i];
                const auto *col = owners[i].tryGet<ColliderComponent>();
                if (!b.inverseMass || !col || col->isTrigger)
                    continue;
                for (const auto &tr : terrains) {
                    if (!tr.comp->collidesWith(*col))
                        continue;
                    if (auto hit = collideTerrain(b, *tr.comp->asset, tr.origin)) {
                        Solver::resolve(b, nullptr, *hit);
                        current[{std::min(tr.id, owners[i].uuid()),
                                 std::max(tr.id, owners[i].uuid())}] = false;
                    }
                }
            }
        for (auto [i, j] : BodyPartition::candidates(bodies)) {
            auto &ea = owners[i], &eb = owners[j];
            const auto *ca = ea.tryGet<ColliderComponent>();
            const auto *cb = eb.tryGet<ColliderComponent>();
            if (!ca || !cb || !ca->collidesWith(*cb))
                continue;
            auto &a = bodies[i], &b = bodies[j];
            auto hit = CollisionWorld::pair(a, b);
            if (!hit)
                continue;
            bool isTrig = ca->isTrigger || cb->isTrigger;
            current[{std::min(ea.uuid(), eb.uuid()), std::max(ea.uuid(), eb.uuid())}] = isTrig;
            if (!isTrig)
                Solver::resolve(a, &b, *hit);
        }
    }

    // Write back simulated state ONLY for dynamic bodies (protects parented static/kinematic OBBs).
    for (size_t i = 0; i < bodies.size(); ++i) {
        auto &e = owners[i];
        if (auto *rb = e.tryGet<RigidBodyComponent>(); rb && bodies[i].inverseMass > 0) {
            if (e.parentId() == 0) {
                e.transform().position = bodies[i].position;
            } else if (Entity par = find(e.parentId())) {
                Mat4 invParent = inverseAffine(worldTransform(par, false).toMat4());
                e.transform().position = transformPoint(invParent, bodies[i].position);
            }
            rb->velocity = bodies[i].velocity;
            rb->grounded = bodies[i].grounded;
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
            Entity e = find(selfId);
            if (!e.active())
                return;
            auto *bc = e.tryGet<BehaviorComponent>();
            if (!bc)
                return;
            const auto sc = bc->instances.size();
            for (size_t k = 0; k < sc; ++k) {
                if (sceneGeneration != gen || !e.active())
                    break;
                Entity other = otherId ? find(otherId) : Entity{};
                Entity *otherPtr = other ? &other : nullptr;
                auto &s = *bc->instances[k];
                if (!s.started)
                    continue;
                if (phase == ContactPhase::Enter) {
                    if (trigger) s.onTriggerEnter(otherPtr);
                    else s.onCollisionEnter(otherPtr);
                } else if (phase == ContactPhase::Stay) {
                    if (trigger) s.onTriggerStay(otherPtr);
                    else s.onCollisionStay(otherPtr);
                } else {
                    if (trigger) s.onTriggerExit(otherPtr);
                    else s.onCollisionExit(otherPtr);
                }
            }
        };
        if (phase != ContactPhase::Exit && (!find(y) || (x && !find(x))))
            return;
        notify(x, y);
        notify(y, x);
    };

    Contacts prevContacts = std::move(previous);
    previous.clear();

    for (const auto &[pair, trigger] : current) {
        if (sceneGeneration != gen)
            return;
        bool existed = prevContacts.find(pair) != prevContacts.end();
        dispatch(pair.first, pair.second, trigger,
                 existed ? ContactPhase::Stay : ContactPhase::Enter);
    }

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
