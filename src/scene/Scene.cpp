#include "scene/Scene.hpp"
#include "core/Profile.hpp"
#include "scene/BehaviorRegistry.hpp"
#include <algorithm>
#include <stdexcept>

namespace sos {

Scene::Scene() : physics(std::make_unique<JoltWorld>()) {}

Scene::~Scene() {
    if (physics)
        physics->clear();
    navMesh.reset();
    registry_.clear();
    uuidMap_.clear();
}

void Scene::clear() {
    ++sceneGeneration;
    if (physics)
        physics->clear();
    navMesh.reset();
    registry_.clear();
    uuidMap_.clear();
    previous.clear();
    next = 1;
    cameraTarget = 0;
    requestedScene_.reset();
    requestedQuit_ = false;
    clock.reset();
}

Entity Scene::spawn(std::string name, Vec3 position) { return spawnWithId(next++, std::move(name), position); }

Entity Scene::spawnWithId(std::uint64_t id, std::string name, Vec3 position) {
    if (id == 0)
        throw std::invalid_argument("Entity ID must be non-zero");
    if (uuidMap_.find(id) != uuidMap_.end())
        throw std::invalid_argument("Duplicate entity ID");

    const entt::entity h = registry_.create();
    registry_.emplace<IdComponent>(h, id);
    registry_.emplace<TagComponent>(h, std::move(name), true);
    registry_.emplace<RelationshipComponent>(h);
    auto &tr = registry_.emplace<TransformComponent>(h);
    tr.position = position;
    tr.dirty = true;

    uuidMap_.emplace(id, h);
    if (next <= id)
        next = id + 1;
    return Entity{h, this};
}

void Scene::setNextEntityId(std::uint64_t nextId) {
    std::uint64_t minAllowed = 1;
    for (auto &&[h, idComp] : registry_.view<IdComponent>().each()) {
        (void)h;
        if (idComp.id >= minAllowed)
            minAllowed = idComp.id + 1;
    }
    next = std::max(nextId, minAllowed);
}

void Scene::flushDestroyed() {
    if (dispatchDepth == 0)
        compactDead();
}

Entity Scene::find(std::uint64_t id) const {
    auto it = uuidMap_.find(id);
    if (it == uuidMap_.end())
        return {};
    Entity e{it->second, const_cast<Scene *>(this)};
    return e.active() ? e : Entity{};
}

Entity Scene::findByName(std::string_view name) const {
    for (auto &&[h, tag] : registry_.view<TagComponent>(entt::exclude<PendingDestroyComponent>).each()) {
        if (tag.active && tag.name == name)
            return Entity{h, const_cast<Scene *>(this)};
    }
    return {};
}

std::vector<Entity> Scene::entities() const {
    std::vector<Entity> out;
    auto view = registry_.view<IdComponent>(entt::exclude<PendingDestroyComponent>);
    out.reserve(view.size_hint());
    for (auto h : view)
        out.emplace_back(h, const_cast<Scene *>(this));
    // Preserve ascending creation / UUID order for deterministic iteration & hierarchy panels.
    std::sort(out.begin(), out.end(), [](const Entity &a, const Entity &b) {
        return a.uuid() < b.uuid();
    });
    return out;
}

void Scene::reparent(Entity child, std::uint64_t newParentId) {
    if (!child.active())
        return;
    auto &rel = child.get<RelationshipComponent>();
    if (rel.parent == newParentId)
        return;
    if (newParentId == child.uuid())
        throw std::invalid_argument("Entity cannot be its own parent");

    Entity newParent;
    if (newParentId != 0) {
        newParent = find(newParentId);
        if (!newParent)
            throw std::invalid_argument("Parent entity does not exist");
        for (Entity cur = newParent; cur.valid(); cur = cur.parentId() ? find(cur.parentId()) : Entity{}) {
            if (cur.uuid() == child.uuid())
                throw std::invalid_argument("Cyclic entity hierarchy");
            if (cur.parentId() == 0)
                break;
        }
    }

    if (Entity oldParent = rel.parent ? find(rel.parent) : Entity{}) {
        auto &kids = oldParent.get<RelationshipComponent>().children;
        kids.erase(std::remove(kids.begin(), kids.end(), child.uuid()), kids.end());
    }
    rel.parent = newParentId;
    if (newParent)
        newParent.get<RelationshipComponent>().children.push_back(child.uuid());
    child.get<TransformComponent>().dirty = true;
}

void Scene::destroySubtree(Entity root) {
    if (!root.active())
        return;
    const std::uint64_t rootId = root.uuid();
    if (Entity p = root.parentId() ? find(root.parentId()) : Entity{}) {
        auto &kids = p.get<RelationshipComponent>().children;
        kids.erase(std::remove(kids.begin(), kids.end(), rootId), kids.end());
    }

    std::vector<Entity> stack{root};
    while (!stack.empty()) {
        Entity cur = stack.back();
        stack.pop_back();
        if (!cur.valid() || cur.has<PendingDestroyComponent>())
            continue;
        registry_.emplace<PendingDestroyComponent>(cur.handle_);
        cur.get<TagComponent>().active = false;
        auto &rel = cur.get<RelationshipComponent>();
        for (auto cid : rel.children) {
            if (auto it = uuidMap_.find(cid); it != uuidMap_.end()) {
                Entity kid{it->second, this};
                if (kid.valid() && !kid.has<PendingDestroyComponent>())
                    stack.push_back(kid);
            }
        }
        rel.children.clear();
        rel.parent = 0;
    }
}

void Scene::compactDead() {
    std::vector<entt::entity> dead;
    for (auto h : registry_.view<PendingDestroyComponent>())
        dead.push_back(h);
    for (auto h : dead) {
        if (const auto *idComp = registry_.try_get<IdComponent>(h))
            uuidMap_.erase(idComp->id);
        registry_.destroy(h);
    }
}

WorldTransform Scene::worldTransform(const Entity &e, bool interpolated) const {
    if (!e.valid())
        return {};
    auto &tr = const_cast<Entity &>(e).get<TransformComponent>();
    const auto *rel = e.tryGet<RelationshipComponent>();
    const std::uint64_t pid = rel ? rel->parent : 0;
    const bool hasBody = e.has<RigidBodyComponent>();
    const bool useInterp = interpolated && interpolateTransforms && hasBody;

    if (!useInterp) {
        WorldTransform parentWorld{};
        std::uint64_t parentVer = 0;
        if (pid != 0) {
            if (Entity p = find(pid)) {
                parentWorld = worldTransform(p, false);
                parentVer = p.worldVersion();
            }
        }
        if (tr.dirty || tr.worldVersion == 0 ||
            (pid != 0 && tr.cachedParentVersion != parentVer)) {
            WorldTransform local = tr.toWorld();
            WorldTransform wt = pid != 0 ? WorldTransform::compose(parentWorld, local) : local;
            tr.worldMatrix = wt.toMat4();
            tr.cachedParentVersion = parentVer;
            ++tr.worldVersion;
            tr.dirty = false;
            return wt;
        }
        return WorldTransform{Vec3(tr.worldMatrix[3]), Vec3(tr.worldMatrix[0]),
                              Vec3(tr.worldMatrix[1]), Vec3(tr.worldMatrix[2])};
    }

    WorldTransform local = tr.interpolated(clock.alpha()).toWorld();
    if (pid != 0) {
        if (Entity p = find(pid))
            return WorldTransform::compose(worldTransform(p, true), local);
    }
    return local;
}

void Scene::updateWorldTransforms() {
    SOS_PROFILE_SCOPE_N("Scene::updateWorldTransforms");
    for (auto &&[h, tr] : registry_.view<TransformComponent>(entt::exclude<PendingDestroyComponent>).each()) {
        Entity e{h, this};
        WorldTransform wt = worldTransform(e, false);
        tr.worldMatrix = wt.toMat4();
        ++tr.worldVersion;
        tr.dirty = false;
    }
}

void Scene::enableWorld(Seeds seeds, int radius, int budget) {
    if (procedural)
        throw std::logic_error("World already attached");
    procedural = std::make_unique<ProceduralWorld>(terrain, seeds, radius, budget);
}

void Scene::startScripts() {
    DispatchScope scope(*this);
    const std::uint64_t gen = sceneGeneration;
    std::vector<entt::entity> snapshot;
    for (auto h : registry_.view<IdComponent>(entt::exclude<PendingDestroyComponent>))
        snapshot.push_back(h);

    for (auto h : snapshot) {
        if (sceneGeneration != gen || !registry_.valid(h))
            return;
        Entity e{h, this};
        if (!e.active())
            continue;
        if (auto *sc = e.tryGet<ScriptComponent>()) {
            if (sc->enabled && !sc->runtimeAttached) {
                sc->runtimeAttached = true;
                BehaviorRegistry::global().attachToEntity(e, *sc);
            }
        }
        if (auto *bc = e.tryGet<BehaviorComponent>()) {
            const auto count = bc->instances.size();
            for (std::size_t k = 0; k < count; ++k) {
                if (sceneGeneration != gen || !e.active())
                    break;
                auto *b = bc->instances[k].get();
                if (!b->started) {
                    b->started = true;
                    b->onStart();
                    if (sceneGeneration != gen)
                        return;
                }
            }
        }
    }
}

void Scene::fixed(double dt) {
    SOS_PROFILE_SCOPE_N("Scene::fixed");
    DispatchScope scope(*this);
    const std::uint64_t gen = sceneGeneration;
    startScripts();
    if (sceneGeneration != gen)
        return;

    for (auto &&[h, tr, rb] : registry_.view<TransformComponent, RigidBodyComponent>(
             entt::exclude<PendingDestroyComponent>).each()) {
        (void)h;
        (void)rb;
        tr.snapshot();
    }

    std::vector<entt::entity> snapshot;
    for (auto h : registry_.view<BehaviorComponent>(entt::exclude<PendingDestroyComponent>))
        snapshot.push_back(h);

    for (auto h : snapshot) {
        if (sceneGeneration != gen || !registry_.valid(h))
            return;
        Entity e{h, this};
        if (!e.active())
            continue;
        if (auto *bc = e.tryGet<BehaviorComponent>()) {
            const auto count = bc->instances.size();
            for (std::size_t k = 0; k < count; ++k) {
                if (sceneGeneration != gen || !e.active())
                    break;
                auto *b = bc->instances[k].get();
                if (b->started) {
                    b->onFixedUpdate(dt);
                    if (sceneGeneration != gen)
                        return;
                }
            }
        }
    }
    if (navMesh)
        navMesh->updateCrowd(dt, *this);
    if (physics)
        physics->step(dt, *this);
}

void Scene::tick(double dt, const GameInput &frame) {
    SOS_PROFILE_SCOPE_N("Scene::tick");
    if (!std::isfinite(dt) || dt < 0)
        throw std::invalid_argument("Invalid frame delta");
    dt = std::min(dt, .2);
    input = frame;
    {
        DispatchScope scope(*this);
        const std::uint64_t gen = sceneGeneration;
        startScripts();
        if (sceneGeneration != gen)
            return;
        if (procedural)
            procedural->update(rig.camera.position, dt);
        onUpdate(dt);
        if (sceneGeneration != gen)
            return;

        std::vector<entt::entity> snapshot;
        for (auto h : registry_.view<BehaviorComponent>(entt::exclude<PendingDestroyComponent>))
            snapshot.push_back(h);

        for (auto h : snapshot) {
            if (sceneGeneration != gen || !registry_.valid(h))
                return;
            Entity e{h, this};
            if (!e.active())
                continue;
            if (auto *bc = e.tryGet<BehaviorComponent>()) {
                const auto count = bc->instances.size();
                for (std::size_t k = 0; k < count; ++k) {
                    if (sceneGeneration != gen || !e.active())
                        break;
                    auto *b = bc->instances[k].get();
                    if (b->started) {
                        b->onUpdate(dt);
                        if (sceneGeneration != gen)
                            return;
                    }
                }
            }
        }

        clock.advance(dt, [&](double step) {
            if (sceneGeneration == gen)
                fixed(step);
        });
        if (sceneGeneration != gen)
            return;

        // Advance deterministic particle emitters and 3D ribbon trails at latest world poses.
        for (auto h : registry_.view<TransformComponent>(entt::exclude<PendingDestroyComponent>)) {
            Entity e{h, this};
            if (!e.active())
                continue;
            auto *particles = e.tryGet<ParticleEmitterComponent>();
            auto *trail = e.tryGet<TrailComponent>();
            if (particles || trail) {
                WorldTransform wt = worldTransform(e, interpolateTransforms);
                if (particles) {
                    Vec3 up = length(wt.col1) > 1e-6f ? unit(wt.col1) : Vec3{0.f, 1.f, 0.f};
                    particles->step(dt, wt.position, up);
                }
                if (trail)
                    trail->step(dt, wt.position);
            }
        }

        if (Entity target = find(cameraTarget)) {
            auto pos = worldTransform(target, interpolateTransforms).position;
            rig.follow(pos, dt, this, &target);
        }
    }
    compactDead();
}

void Scene::stepEffects(double dt) {
    dt = std::clamp(dt, 0.0, 0.2);
    if (dt <= 0.0)
        return;
    for (auto h : registry_.view<TransformComponent>(entt::exclude<PendingDestroyComponent>)) {
        Entity e{h, this};
        if (!e.active())
            continue;
        auto *particles = e.tryGet<ParticleEmitterComponent>();
        auto *trail = e.tryGet<TrailComponent>();
        if (particles || trail) {
            WorldTransform wt = worldTransform(e, false);
            if (particles) {
                Vec3 up = length(wt.col1) > 1e-6f ? unit(wt.col1) : Vec3{0.f, 1.f, 0.f};
                particles->step(dt, wt.position, up);
            }
            if (trail)
                trail->step(dt, wt.position);
        }
    }
}

void Scene::invalidateReflectionProbes() {
    for (auto &&[h, probe] : registry_.view<ReflectionProbeComponent>(
             entt::exclude<PendingDestroyComponent>).each()) {
        (void)h;
        probe.dirty = true;
    }
}

} // namespace sos
