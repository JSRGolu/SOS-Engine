#include "scene/Scene.hpp"
#include "ai/NavAgentComponent.hpp"
#include "core/Profile.hpp"
#include "scene/BehaviorRegistry.hpp"
#include "scene/CharacterControllerComponent.hpp"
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
    {
        std::vector<entt::entity> allBeh;
        for (auto h : registry_.view<BehaviorComponent>())
            allBeh.push_back(h);
        for (auto h : allBeh) {
            if (!registry_.valid(h))
                continue;
            if (auto *bc = registry_.try_get<BehaviorComponent>(h)) {
                for (auto &b : bc->instances) {
                    if (b && b->started)
                        b->onDestroy();
                }
            }
        }
    }
    if (physics)
        physics->clear();
    navMesh.reset();
    procedural.reset();
    terrain.regenerate(Seeds{});
    registry_.clear();
    uuidMap_.clear();
    previous.clear();
    next = 1;
    cameraTarget = 0;
    lighting = SceneLighting{};
    rig = CameraRig{};
    {
        IAudioBackend *attachedAudio = audio.engine();
        audio.stopAll(0.015f, true);
        audio = SceneAudio{};
        if (attachedAudio)
            audio.attach(attachedAudio);
    }
    input = {};
    latchedFixedInput_ = {};
    hasLatchedEdges_ = false;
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
    const entt::entity h = it->second;
    if (!registry_.valid(h) || registry_.all_of<PendingDestroyComponent>(h))
        return {};
    return Entity{h, const_cast<Scene *>(this)};
}

Entity Scene::findByName(std::string_view name, bool includeInactive) const {
    for (auto &&[h, tag] : registry_.view<TagComponent>(entt::exclude<PendingDestroyComponent>).each()) {
        if ((includeInactive || tag.active) && tag.name == name)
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
    if (!child.valid())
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
    if (!root.valid())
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
        if (!cur.valid())
            continue;
        registry_.emplace<PendingDestroyComponent>(cur.handle_);
        cur.get<TagComponent>().active = false;
        auto &rel = cur.get<RelationshipComponent>();
        for (auto cid : rel.children) {
            if (auto it = uuidMap_.find(cid); it != uuidMap_.end()) {
                Entity kid{it->second, this};
                if (kid.valid())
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
        if (!registry_.valid(h))
            continue;
        if (auto *bc = registry_.try_get<BehaviorComponent>(h)) {
            for (auto &b : bc->instances) {
                if (b && b->started)
                    b->onDestroy();
            }
        }
        if (const auto *idComp = registry_.try_get<IdComponent>(h))
            uuidMap_.erase(idComp->id);
        if (registry_.valid(h))
            registry_.destroy(h);
    }
}

WorldTransform Scene::worldTransform(const Entity &e, bool interpolated) const {
    if (!e.valid())
        return {};
    auto &tr = const_cast<Entity &>(e).get<TransformComponent>();
    const auto *rel = e.tryGet<RelationshipComponent>();
    const std::uint64_t pid = rel ? rel->parent : 0;
    const bool hasSimBody = e.has<RigidBodyComponent>() ||
                            e.has<CharacterControllerComponent>() ||
                            e.has<NavAgentComponent>();
    const bool useInterp = interpolated && interpolateTransforms;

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

    WorldTransform local = hasSimBody ? tr.interpolated(clock.alpha()).toWorld() : tr.toWorld();
    if (pid != 0) {
        if (Entity p = find(pid))
            return WorldTransform::compose(worldTransform(p, true), local);
    }
    return local;
}

void Scene::updateWorldTransforms() {
    SOS_PROFILE_SCOPE_N("Scene::updateWorldTransforms");
    for (auto h : registry_.view<TransformComponent>(entt::exclude<PendingDestroyComponent>))
        (void)worldTransform(Entity{h, this}, false);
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
        if (sceneGeneration != gen)
            return;
        if (!registry_.valid(h))
            continue;
        Entity e{h, this};
        if (!e.active())
            continue;
        if (auto *sc = e.tryGet<ScriptComponent>()) {
            if (sc->enabled && !sc->runtimeAttached) {
                sc->runtimeAttached = true;
                BehaviorRegistry::global().attachToEntity(e, *sc);
            }
        }
        for (std::size_t k = 0;; ++k) {
            if (sceneGeneration != gen)
                return;
            if (!e.active())
                break;
            auto *bc = e.tryGet<BehaviorComponent>();
            if (!bc || k >= bc->instances.size())
                break;
            auto *b = bc->instances[k].get();
            if (b && !b->started) {
                b->started = true;
                b->onStart();
                if (sceneGeneration != gen)
                    return;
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

    for (auto &&[h, tr] :
         registry_.view<TransformComponent>(entt::exclude<PendingDestroyComponent>).each()) {
        if (registry_.any_of<RigidBodyComponent, CharacterControllerComponent, NavAgentComponent>(h))
            tr.snapshot();
    }

    std::vector<entt::entity> snapshot;
    for (auto h : registry_.view<BehaviorComponent>(entt::exclude<PendingDestroyComponent>))
        snapshot.push_back(h);

    for (auto h : snapshot) {
        if (sceneGeneration != gen)
            return;
        if (!registry_.valid(h))
            continue;
        Entity e{h, this};
        if (!e.active())
            continue;
        for (std::size_t k = 0;; ++k) {
            if (sceneGeneration != gen)
                return;
            if (!e.active())
                break;
            auto *bc = e.tryGet<BehaviorComponent>();
            if (!bc || k >= bc->instances.size())
                break;
            auto *b = bc->instances[k].get();
            if (b && b->started) {
                b->onFixedUpdate(dt);
                if (sceneGeneration != gen)
                    return;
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

    auto latchEdge = [&](bool flag, bool &dst) {
        if (flag) {
            dst = true;
            hasLatchedEdges_ = true;
        }
    };
    latchEdge(frame.jump, latchedFixedInput_.jump);
    latchEdge(frame.fire, latchedFixedInput_.fire);
    latchEdge(frame.interact, latchedFixedInput_.interact);
    latchEdge(frame.epoch, latchedFixedInput_.epoch);
    latchEdge(frame.cameraToggle, latchedFixedInput_.cameraToggle);
    latchEdge(frame.mouseLeft.pressed, latchedFixedInput_.mouseLeft.pressed);
    latchEdge(frame.mouseLeft.released, latchedFixedInput_.mouseLeft.released);
    latchEdge(frame.mouseRight.pressed, latchedFixedInput_.mouseRight.pressed);
    latchEdge(frame.mouseRight.released, latchedFixedInput_.mouseRight.released);
    latchEdge(frame.mouseMiddle.pressed, latchedFixedInput_.mouseMiddle.pressed);
    latchEdge(frame.mouseMiddle.released, latchedFixedInput_.mouseMiddle.released);
    for (const auto &[actionName, state] : frame.actions) {
        if (state.pressed || state.released) {
            auto &dst = latchedFixedInput_.actions[actionName];
            dst.pressed |= state.pressed;
            dst.released |= state.released;
            hasLatchedEdges_ = true;
        }
    }
    for (const auto &[keyCode, state] : frame.keys) {
        if (state.pressed || state.released) {
            auto &dst = latchedFixedInput_.keys[keyCode];
            dst.pressed |= state.pressed;
            dst.released |= state.released;
            hasLatchedEdges_ = true;
        }
    }

    {
        DispatchScope scope(*this);
        const std::uint64_t gen = sceneGeneration;

        // Dispatch onEnable/onDisable transitions for started behaviors when TagComponent::active flips.
        {
            std::vector<entt::entity> activeSnap;
            for (auto h : registry_.view<BehaviorComponent>(entt::exclude<PendingDestroyComponent>))
                activeSnap.push_back(h);
            for (auto h : activeSnap) {
                if (sceneGeneration != gen)
                    return;
                if (!registry_.valid(h))
                    continue;
                Entity e{h, this};
                const bool nowActive = e.active();
                for (std::size_t k = 0;; ++k) {
                    if (sceneGeneration != gen)
                        return;
                    if (!registry_.valid(h))
                        break;
                    auto *bc = e.tryGet<BehaviorComponent>();
                    if (!bc || k >= bc->instances.size())
                        break;
                    auto *b = bc->instances[k].get();
                    if (b && b->started && b->wasActive_ != nowActive) {
                        b->wasActive_ = nowActive;
                        if (nowActive)
                            b->onEnable();
                        else
                            b->onDisable();
                        if (sceneGeneration != gen)
                            return;
                    }
                }
            }
        }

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
            if (sceneGeneration != gen)
                return;
            if (!registry_.valid(h))
                continue;
            Entity e{h, this};
            if (!e.active())
                continue;
            for (std::size_t k = 0;; ++k) {
                if (sceneGeneration != gen)
                    return;
                if (!e.active())
                    break;
                auto *bc = e.tryGet<BehaviorComponent>();
                if (!bc || k >= bc->instances.size())
                    break;
                auto *b = bc->instances[k].get();
                if (b && b->started) {
                    b->onUpdate(dt);
                    if (sceneGeneration != gen)
                        return;
                }
            }
        }

        bool firstSubstep = true;
        clock.advance(dt, [&](double step) {
            if (sceneGeneration != gen)
                return;
            if (firstSubstep) {
                firstSubstep = false;
                if (hasLatchedEdges_) {
                    input.jump |= latchedFixedInput_.jump;
                    input.fire |= latchedFixedInput_.fire;
                    input.interact |= latchedFixedInput_.interact;
                    input.epoch |= latchedFixedInput_.epoch;
                    input.cameraToggle |= latchedFixedInput_.cameraToggle;
                    input.mouseLeft.pressed |= latchedFixedInput_.mouseLeft.pressed;
                    input.mouseLeft.released |= latchedFixedInput_.mouseLeft.released;
                    input.mouseRight.pressed |= latchedFixedInput_.mouseRight.pressed;
                    input.mouseRight.released |= latchedFixedInput_.mouseRight.released;
                    input.mouseMiddle.pressed |= latchedFixedInput_.mouseMiddle.pressed;
                    input.mouseMiddle.released |= latchedFixedInput_.mouseMiddle.released;
                    for (const auto &[actionName, state] : latchedFixedInput_.actions) {
                        auto &dst = input.actions[actionName];
                        dst.pressed |= state.pressed;
                        dst.released |= state.released;
                    }
                    for (const auto &[keyCode, state] : latchedFixedInput_.keys) {
                        auto &dst = input.keys[keyCode];
                        dst.pressed |= state.pressed;
                        dst.released |= state.released;
                    }
                    latchedFixedInput_ = {};
                    hasLatchedEdges_ = false;
                }
            } else {
                input.jump = false;
                input.fire = false;
                input.interact = false;
                input.epoch = false;
                input.cameraToggle = false;
                input.mouseLeft.pressed = false;
                input.mouseLeft.released = false;
                input.mouseRight.pressed = false;
                input.mouseRight.released = false;
                input.mouseMiddle.pressed = false;
                input.mouseMiddle.released = false;
                for (auto &[actionName, state] : input.actions) {
                    (void)actionName;
                    state.pressed = false;
                    state.released = false;
                }
                for (auto &[keyCode, state] : input.keys) {
                    (void)keyCode;
                    state.pressed = false;
                    state.released = false;
                }
            }
            fixed(step);
        });
        if (sceneGeneration != gen)
            return;

        // Post-physics onLateUpdate pass (camera rigs, bone-attached objects, HUD sync).
        {
            SOS_PROFILE_SCOPE_N("Scene::lateUpdate");
            std::vector<entt::entity> lateSnap;
            for (auto h : registry_.view<BehaviorComponent>(entt::exclude<PendingDestroyComponent>))
                lateSnap.push_back(h);
            for (auto h : lateSnap) {
                if (sceneGeneration != gen)
                    return;
                if (!registry_.valid(h))
                    continue;
                Entity e{h, this};
                if (!e.active())
                    continue;
                for (std::size_t k = 0;; ++k) {
                    if (sceneGeneration != gen)
                        return;
                    if (!e.active())
                        break;
                    auto *bc = e.tryGet<BehaviorComponent>();
                    if (!bc || k >= bc->instances.size())
                        break;
                    auto *b = bc->instances[k].get();
                    if (b && b->started) {
                        b->onLateUpdate(dt);
                        if (sceneGeneration != gen)
                            return;
                    }
                }
            }
        }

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
