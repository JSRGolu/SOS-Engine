#include "assets/ModelAsset.hpp"
#include "scene/AnimationPlayer.hpp"
#include "scene/Entity.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
namespace sos {
void ModelAsset::recomputeBounds() {
    bool any = false;
    Vec3 lo{}, hi{};
    auto include = [&](Vec3 p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            return;
        if (!any) {
            lo = hi = p;
            any = true;
        } else {
            lo.x = std::min(lo.x, p.x);
            lo.y = std::min(lo.y, p.y);
            lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x);
            hi.y = std::max(hi.y, p.y);
            hi.z = std::max(hi.z, p.z);
        }
    };
    std::vector<bool> subMeshHasBounds(subMeshes.size(), false);
    for (size_t si = 0; si < subMeshes.size(); ++si) {
        auto &sm = subMeshes[si];
        bool smAny = false;
        Vec3 sLo{}, sHi{};
        if (sm.mesh) {
            for (const auto &v : *sm.mesh) {
                if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
                    continue;
                Vec3 p{v.x, v.y, v.z};
                if (!smAny) {
                    sLo = sHi = p;
                    smAny = true;
                } else {
                    sLo.x = std::min(sLo.x, p.x);
                    sLo.y = std::min(sLo.y, p.y);
                    sLo.z = std::min(sLo.z, p.z);
                    sHi.x = std::max(sHi.x, p.x);
                    sHi.y = std::max(sHi.y, p.y);
                    sHi.z = std::max(sHi.z, p.z);
                }
            }
        }
        sm.boundsMin = sLo;
        sm.boundsMax = sHi;
        subMeshHasBounds[si] = smAny;
    }
    // Compute world bounds iteratively across all nodes (immune to cycles & deep hierarchies).
    std::vector<WorldTransform> world(nodes.size());
    std::vector<std::uint8_t> state(nodes.size(), 0); // 0=unvisited, 1=visiting, 2=done
    std::vector<size_t> chain;
    auto localOf = [&](size_t idx) -> WorldTransform {
        const auto &n = nodes[idx];
        TransformComponent tc;
        tc.position = n.position;
        tc.orientation = n.rotation;
        tc.scale = n.scale;
        return tc.toWorld();
    };
    for (size_t start = 0; start < nodes.size(); ++start) {
        if (state[start] == 2)
            continue;
        chain.clear();
        size_t cur = start;
        bool cycle = false;
        while (true) {
            if (state[cur] == 2)
                break;
            if (state[cur] == 1) {
                cycle = true;
                break;
            }
            state[cur] = 1;
            chain.push_back(cur);
            int p = nodes[cur].parentIndex;
            if (p < 0 || size_t(p) >= nodes.size())
                break;
            cur = size_t(p);
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            size_t idx = *it;
            WorldTransform local = localOf(idx);
            int p = nodes[idx].parentIndex;
            if (!cycle && p >= 0 && size_t(p) < nodes.size() && state[size_t(p)] == 2)
                world[idx] = WorldTransform::compose(world[size_t(p)], local);
            else
                world[idx] = local;
            state[idx] = 2;
        }
    }
    if (nodes.empty()) {
        for (size_t si = 0; si < subMeshes.size(); ++si) {
            if (!subMeshHasBounds[si])
                continue;
            include(subMeshes[si].boundsMin);
            include(subMeshes[si].boundsMax);
        }
    } else {
        for (size_t i = 0; i < nodes.size(); ++i) {
            const WorldTransform &wt = world[i];
            for (int smIdx : nodes[i].subMeshes) {
                if (smIdx < 0 || size_t(smIdx) >= subMeshes.size() ||
                    !subMeshHasBounds[size_t(smIdx)])
                    continue;
                const auto &sm = subMeshes[size_t(smIdx)];
                Vec3 corners[2] = {sm.boundsMin, sm.boundsMax};
                for (int cx = 0; cx < 2; ++cx)
                    for (int cy = 0; cy < 2; ++cy)
                        for (int cz = 0; cz < 2; ++cz)
                            include(wt.transformPoint(
                                {corners[cx].x, corners[cy].y, corners[cz].z}));
            }
        }
    }
    boundsMin = lo;
    boundsMax = hi;
    if (any) {
        Vec3 ext{std::max(std::abs(lo.x), std::abs(hi.x)),
                 std::max(std::abs(lo.y), std::abs(hi.y)),
                 std::max(std::abs(lo.z), std::abs(hi.z))};
        boundingRadius = length(ext);
    } else {
        boundingRadius = 1.;
    }
}

Entity ModelAsset::spawnInto(Scene &scene, std::string name, Vec3 position,
                             std::string_view assetTagPath) const {
    auto modelPtr = std::make_shared<ModelAsset>(*this);
    Entity root = scene.spawn(std::move(name), position);
    const std::uint64_t rootId = root.uuid();
    const std::string tagBase =
        !assetTagPath.empty() ? std::string(assetTagPath) : sourcePath;

    std::vector<std::uint64_t> nodeIds(nodes.size(), 0);
    std::vector<std::uint64_t> skinnedIds;

    auto attachSubMesh = [&](Entity &target, const SubMesh &sm, std::size_t smIndex) {
        MeshComponent mc;
        mc.asset = sm.mesh;
        mc.uvs = sm.uvs;
        mc.skin = sm.skin;
        mc.material = sm.material;
        mc.doubleSided = sm.doubleSided || (sm.material && sm.material->doubleSided);
        if (!tagBase.empty())
            mc.sourceTag = "asset:" + tagBase + "#" + std::to_string(smIndex);
        target.emplace<MeshComponent>(std::move(mc));
        if (sm.skin && sm.skeletonIndex >= 0 && size_t(sm.skeletonIndex) < skeletons.size()) {
            SkinnedMeshComponent sk;
            sk.skeleton = skeletons[size_t(sm.skeletonIndex)];
            target.emplace<SkinnedMeshComponent>(std::move(sk));
            skinnedIds.push_back(target.uuid());
        }
    };

    if (nodes.empty()) {
        for (size_t i = 0; i < subMeshes.size(); ++i) {
            const auto &sm = subMeshes[i];
            if (subMeshes.size() == 1) {
                attachSubMesh(root, sm, i);
            } else {
                auto child = scene.spawn(sm.name.empty() ? "SubMesh_" + std::to_string(i) : sm.name);
                child.setParent(rootId);
                attachSubMesh(child, sm, i);
            }
        }
    } else {
        // First pass: spawn every node entity with its local transform.
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto &n = nodes[i];
            auto ne = scene.spawn(n.name.empty() ? "Node_" + std::to_string(i) : n.name,
                                  n.position);
            auto &ntr = ne.transform();
            ntr.orientation = n.rotation;
            ntr.scale = n.scale;
            nodeIds[i] = ne.uuid();
        }
        // Second pass: link parent-child hierarchy (handles any node ordering in glTF).
        for (size_t i = 0; i < nodes.size(); ++i) {
            auto ne = scene.find(nodeIds[i]);
            if (!ne)
                continue;
            int p = nodes[i].parentIndex;
            if (p >= 0 && size_t(p) < nodeIds.size() && size_t(p) != i && nodeIds[size_t(p)] != 0) {
                try {
                    ne.setParent(nodeIds[size_t(p)]);
                } catch (const std::invalid_argument &) {
                    ne.setParent(rootId);
                }
            } else {
                ne.setParent(rootId);
            }
        }
        // Third pass: attach sub-meshes to their owning nodes.
        for (size_t i = 0; i < nodes.size(); ++i) {
            const auto &n = nodes[i];
            auto ne = scene.find(nodeIds[i]);
            if (!ne || n.subMeshes.empty())
                continue;
            if (n.subMeshes.size() == 1) {
                int smIdx = n.subMeshes[0];
                if (smIdx >= 0 && size_t(smIdx) < subMeshes.size())
                    attachSubMesh(ne, subMeshes[size_t(smIdx)], size_t(smIdx));
            } else {
                for (int smIdx : n.subMeshes) {
                    if (smIdx < 0 || size_t(smIdx) >= subMeshes.size())
                        continue;
                    const auto &sm = subMeshes[size_t(smIdx)];
                    auto sub = scene.spawn(sm.name.empty() ? n.name + "_part" : sm.name);
                    sub.setParent(nodeIds[i]);
                    attachSubMesh(sub, sm, size_t(smIdx));
                }
            }
        }
        // Fourth pass: map every skeleton bone to its spawned node entity.
        for (auto sid : skinnedIds) {
            auto se = scene.find(sid);
            auto *skp = se.tryGet<SkinnedMeshComponent>();
            if (!se || !skp || !skp->skeleton)
                continue;
            auto &sk = *skp;
            sk.boneEntities.resize(sk.skeleton->bones.size(), 0);
            sk.palette.resize(std::min(sk.skeleton->bones.size(), Skeleton::maxBones), Mat4{1.f});
            for (size_t b = 0; b < sk.skeleton->bones.size(); ++b) {
                int ni = sk.skeleton->bones[b].nodeIndex;
                if (ni >= 0 && size_t(ni) < nodeIds.size())
                    sk.boneEntities[b] = nodeIds[size_t(ni)];
            }
        }
    }

    if (!clips.empty() || !skinnedIds.empty()) {
        if (auto r = scene.find(rootId))
            r.attach<AnimationPlayer>(std::move(modelPtr), std::move(nodeIds),
                                      std::move(skinnedIds));
    }
    return scene.find(rootId);
}
} // namespace sos
