#include "scene/Scene.hpp"
#include "scene/BehaviorRegistry.hpp"
#include <algorithm>
#include <stdexcept>
namespace sos {
Scene::~Scene() {
    objects.clear();
    deferredRelease.clear();
    idIndex.clear();
}
void Scene::clear() {
    ++sceneGeneration;
    if (dispatchDepth > 0) {
        for (auto &obj : objects)
            deferredRelease.push_back(std::move(obj));
    }
    objects.clear();
    idIndex.clear();
    previous.clear();
    next = 1;
    cameraTarget = 0;
    requestedScene_.reset();
    requestedQuit_ = false;
    clock.reset();
}
Entity &Scene::spawn(std::string name, Vec3 position) {
    auto id = next++;
    auto e = std::unique_ptr<Entity>(new Entity(*this, id, std::move(name)));
    e->transform.position = position;
    idIndex.emplace(id, objects.size());
    objects.push_back(std::move(e));
    return *objects.back();
}
Entity &Scene::spawnWithId(std::uint64_t id, std::string name, Vec3 position) {
    if (id == 0)
        throw std::invalid_argument("Entity ID must be non-zero");
    if (idIndex.find(id) != idIndex.end())
        throw std::invalid_argument("Duplicate entity ID");
    auto e = std::unique_ptr<Entity>(new Entity(*this, id, std::move(name)));
    e->transform.position = position;
    idIndex.emplace(id, objects.size());
    objects.push_back(std::move(e));
    if (next <= id)
        next = id + 1;
    return *objects.back();
}
void Scene::setNextEntityId(std::uint64_t nextId) {
    std::uint64_t minAllowed = 1;
    for (const auto &obj : objects)
        if (obj->id >= minAllowed)
            minAllowed = obj->id + 1;
    next = std::max(nextId, minAllowed);
}
void Scene::flushDestroyed() {
    if (dispatchDepth == 0)
        compactDead();
}
Entity *Scene::find(std::uint64_t id) const {
    auto it = idIndex.find(id);
    if (it == idIndex.end())
        return nullptr;
    auto *e = objects[it->second].get();
    return e->active() ? e : nullptr;
}
Entity *Scene::findByName(std::string_view name) const {
    for (const auto &obj : objects)
        if (obj->active() && obj->name == name)
            return obj.get();
    return nullptr;
}
void Scene::reparent(Entity &child, std::uint64_t newParentId) {
    if (!child.alive)
        return;
    if (child.parentEntity == newParentId)
        return;
    if (newParentId == child.id)
        throw std::invalid_argument("Entity cannot be its own parent");
    Entity *newParent = nullptr;
    if (newParentId != 0) {
        newParent = find(newParentId);
        if (!newParent)
            throw std::invalid_argument("Parent entity does not exist");
        // Walk ancestors to prevent cycles.
        for (const Entity *cur = newParent; cur != nullptr; cur = find(cur->parentEntity)) {
            if (cur->id == child.id)
                throw std::invalid_argument("Cyclic entity hierarchy");
            if (cur->parentEntity == 0)
                break;
        }
    }
    if (auto *oldParent = find(child.parentEntity)) {
        auto &kids = oldParent->childEntities;
        kids.erase(std::remove(kids.begin(), kids.end(), child.id), kids.end());
    }
    child.parentEntity = newParentId;
    if (newParent)
        newParent->childEntities.push_back(child.id);
    child.worldInitialized = false;
}
void Scene::destroySubtree(Entity &root) {
    if (!root.alive)
        return;
    // Detach root from its parent (if parent is still alive).
    if (auto *p = find(root.parentEntity)) {
        auto &kids = p->childEntities;
        kids.erase(std::remove(kids.begin(), kids.end(), root.id), kids.end());
    }
    // Iteratively cascade-destroy every descendant.
    std::vector<Entity *> stack{&root};
    while (!stack.empty()) {
        Entity *cur = stack.back();
        stack.pop_back();
        if (!cur->alive)
            continue;
        cur->alive = false;
        for (auto cid : cur->childEntities) {
            if (auto it = idIndex.find(cid); it != idIndex.end()) {
                auto *kid = objects[it->second].get();
                if (kid->alive)
                    stack.push_back(kid);
            }
        }
        cur->childEntities.clear();
        cur->parentEntity = 0;
    }
}
void Scene::compactDead() {
    size_t write = 0;
    for (size_t read = 0; read < objects.size(); ++read) {
        if (!objects[read]->active()) {
            idIndex.erase(objects[read]->id);
            continue;
        }
        if (write != read) {
            objects[write] = std::move(objects[read]);
            idIndex[objects[write]->id] = write;
        }
        ++write;
    }
    objects.resize(write);
}
WorldTransform Scene::worldTransform(const Entity &e, bool interpolated) const {
    const double alpha = clock.alpha();
    const bool useInterp = interpolated && interpolateTransforms && e.body.has_value();

    // Fast cached path for non-interpolated queries (static subtrees pay zero trig/matrix work).
    if (!useInterp) {
        const Entity *parent = e.parentEntity ? find(e.parentEntity) : nullptr;
        WorldTransform parentWorld{};
        std::uint64_t parentVer = 0;
        if (parent) {
            parentWorld = worldTransform(*parent, interpolated);
            parentVer = parent->worldVer;
            // If an ancestor is a moving interpolated physics body, compose directly without
            // overwriting the non-interpolated static cache.
            if (interpolated && interpolateTransforms) {
                bool ancestorInterp = false;
                for (const Entity *cur = parent; cur; cur = cur->parentEntity ? find(cur->parentEntity) : nullptr) {
                    if (cur->body.has_value() && cur->transform.hasPrevious) {
                        ancestorInterp = true;
                        break;
                    }
                }
                if (ancestorInterp)
                    return WorldTransform::compose(parentWorld, e.transform.toWorld());
            }
        }
        const auto &tr = e.transform;
        bool dirty = !e.worldInitialized || e.cachedPos != tr.position ||
                     e.cachedRot != tr.rotation || e.cachedScale != tr.scale ||
                     e.cachedOrient != tr.orientation || e.cachedParentVersion != parentVer;
        if (dirty) {
            WorldTransform local = tr.toWorld();
            e.cachedWorld = parent ? WorldTransform::compose(parentWorld, local) : local;
            e.cachedPos = tr.position;
            e.cachedRot = tr.rotation;
            e.cachedScale = tr.scale;
            e.cachedOrient = tr.orientation;
            e.cachedParentVersion = parentVer;
            e.worldInitialized = true;
            ++e.worldVer;
        }
        return e.cachedWorld;
    }

    // Interpolated physics entity path.
    WorldTransform local = e.transform.interpolated(alpha).toWorld();
    if (const Entity *parent = e.parentEntity ? find(e.parentEntity) : nullptr)
        return WorldTransform::compose(worldTransform(*parent, true), local);
    return local;
}
void Scene::enableWorld(Seeds seeds, int radius, int budget) {
    if (procedural)
        throw std::logic_error("World already attached");
    procedural = std::make_unique<ProceduralWorld>(terrain, seeds, radius, budget);
}
void Scene::startScripts() {
    DispatchScope scope(*this);
    const std::uint64_t gen = sceneGeneration;
    auto count = objects.size();
    for (size_t i = 0; i < count; ++i) {
        if (sceneGeneration != gen || i >= objects.size())
            return;
        auto &e = *objects[i];
        if (!e.active())
            continue;
        if (e.script && e.script->enabled && !e.script->runtimeAttached) {
            e.script->runtimeAttached = true;
            BehaviorRegistry::global().attachToEntity(e, *e.script);
        }
        auto sc = e.scripts.size();
        for (size_t k = 0; k < sc; ++k) {
            if (sceneGeneration != gen || !e.active())
                break;
            auto &s = *e.scripts[k];
            if (!s.started) {
                s.started = true;
                s.onStart();
                if (sceneGeneration != gen)
                    return;
            }
        }
    }
}
void Scene::fixed(double dt) {
    DispatchScope scope(*this);
    const std::uint64_t gen = sceneGeneration;
    startScripts();
    if (sceneGeneration != gen)
        return;
    for (auto &e : objects)
        if (e->active() && e->body)
            e->transform.snapshot();
    auto count = objects.size();
    for (size_t i = 0; i < count; ++i) {
        if (sceneGeneration != gen || i >= objects.size())
            return;
        auto &e = *objects[i];
        if (!e.active())
            continue;
        auto sc = e.scripts.size();
        for (size_t k = 0; k < sc; ++k) {
            if (sceneGeneration != gen || !e.active())
                break;
            auto &s = *e.scripts[k];
            if (s.started) {
                s.onFixedUpdate(dt);
                if (sceneGeneration != gen)
                    return;
            }
        }
    }
    simulate(dt);
}
void Scene::tick(double dt, const GameInput &frame) {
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
        auto count = objects.size();
        for (size_t i = 0; i < count; ++i) {
            if (sceneGeneration != gen || i >= objects.size())
                return;
            auto &e = *objects[i];
            if (!e.active())
                continue;
            auto sc = e.scripts.size();
            for (size_t k = 0; k < sc; ++k) {
                if (sceneGeneration != gen || !e.active())
                    break;
                auto &s = *e.scripts[k];
                if (s.started) {
                    s.onUpdate(dt);
                    if (sceneGeneration != gen)
                        return;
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
        for (auto &e : objects) {
            if (!e->active())
                continue;
            if (e->particles || e->trail) {
                WorldTransform wt = worldTransform(*e, interpolateTransforms);
                if (e->particles)
                    e->particles->step(dt, wt.position, unit(wt.col1, {0, 1, 0}));
                if (e->trail)
                    e->trail->step(dt, wt.position);
            }
        }
        if (auto target = find(cameraTarget)) {
            auto pos = worldTransform(*target, interpolateTransforms).position;
            rig.follow(pos, dt, this, target);
        }
    }
    compactDead();
}
void Scene::stepEffects(double dt) {
    dt = std::clamp(dt, 0.0, 0.2);
    if (dt <= 0.0)
        return;
    for (auto &e : objects) {
        if (!e->active())
            continue;
        if (e->particles || e->trail) {
            WorldTransform wt = worldTransform(*e, false);
            if (e->particles)
                e->particles->step(dt, wt.position, unit(wt.col1, {0, 1, 0}));
            if (e->trail)
                e->trail->step(dt, wt.position);
        }
    }
}
void Scene::invalidateReflectionProbes() {
    for (auto &e : objects)
        if (e->active() && e->reflectionProbe)
            e->reflectionProbe->dirty = true;
}
} // namespace sos
