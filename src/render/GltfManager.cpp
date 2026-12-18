#include "render/GltfManager.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "render/FilamentMath.hpp"
#include "scene/Components.hpp"
#include <filament/Engine.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/TransformManager.h>
#include <gltfio/Animator.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/FilamentInstance.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>
#include <utils/EntityManager.h>
#include <cmath>
#include <fstream>
#include <unordered_set>

namespace sos {

void GltfManager::init(filament::Engine *engine, filament::Scene *scene) {
    engine_ = engine;
    scene_ = scene;
    if (!engine_)
        return;

    matProvider_ = filament::gltfio::createUbershaderProvider(
        engine_, UBERARCHIVE_DEFAULT_DATA, UBERARCHIVE_DEFAULT_SIZE);

    filament::gltfio::AssetConfiguration ac{};
    ac.engine = engine_;
    ac.materials = matProvider_;
    assetLoader_ = filament::gltfio::AssetLoader::create(ac);

    filament::gltfio::ResourceConfiguration rc{};
    rc.engine = engine_;
    rc.normalizeSkinningWeights = true;
    resourceLoader_ = new filament::gltfio::ResourceLoader(rc);
    stbProvider_ = filament::gltfio::createStbProvider(engine_);
    ktxProvider_ = filament::gltfio::createKtx2Provider(engine_);
    resourceLoader_->addTextureProvider("image/png", stbProvider_);
    resourceLoader_->addTextureProvider("image/jpeg", stbProvider_);
    resourceLoader_->addTextureProvider("image/ktx2", ktxProvider_);
}

void GltfManager::destroyEntry(LoadedEntry &entry) {
    if (entry.asset) {
        if (scene_ && entry.inScene) {
            scene_->removeEntities(entry.asset->getEntities(), entry.asset->getEntityCount());
            entry.inScene = false;
        }
        if (assetLoader_) {
            assetLoader_->destroyAsset(entry.asset);
        }
        entry.asset = nullptr;
    }
}

void GltfManager::clear() {
    for (auto &[id, e] : entries_)
        destroyEntry(e);
    entries_.clear();

    if (resourceLoader_) {
        resourceLoader_->asyncCancelLoad();
        delete resourceLoader_;
        resourceLoader_ = nullptr;
    }
    if (stbProvider_) {
        delete stbProvider_;
        stbProvider_ = nullptr;
    }
    if (ktxProvider_) {
        delete ktxProvider_;
        ktxProvider_ = nullptr;
    }
    if (assetLoader_) {
        filament::gltfio::AssetLoader::destroy(&assetLoader_);
        assetLoader_ = nullptr;
    }
    if (matProvider_) {
        matProvider_->destroyMaterials();
        delete matProvider_;
        matProvider_ = nullptr;
    }
    scene_ = nullptr;
    engine_ = nullptr;
}

GltfManager::LoadedEntry *GltfManager::loadOrGet(std::uint64_t uuid, const std::string &path) {
    if (!assetLoader_ || !resourceLoader_ || path.empty())
        return nullptr;

    auto it = entries_.find(uuid);
    if (it != entries_.end()) {
        if (it->second.path == path)
            return &it->second;
        destroyEntry(it->second);
        entries_.erase(it);
    }

    auto fsPath = AssetPaths::utf8ToPath(path);
    std::ifstream in(fsPath, std::ios::binary | std::ios::ate);
    if (!in) {
        Log::warn("GltfManager: could not open glTF/GLB '" + path + "'");
        return nullptr;
    }
    const auto sz = in.tellg();
    if (sz <= 0)
        return nullptr;
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    if (!in.read(reinterpret_cast<char *>(bytes.data()), sz))
        return nullptr;

    filament::gltfio::FilamentAsset *asset =
        assetLoader_->createAsset(bytes.data(), std::uint32_t(bytes.size()));
    if (!asset) {
        Log::warn("GltfManager: failed to parse glTF/GLB '" + path + "'");
        return nullptr;
    }

    if (!resourceLoader_->loadResources(asset)) {
        Log::warn("GltfManager: failed to load resources for '" + path + "'");
        assetLoader_->destroyAsset(asset);
        return nullptr;
    }
    asset->releaseSourceData();

    LoadedEntry entry;
    entry.path = path;
    entry.asset = asset;
    if (scene_) {
        scene_->addEntities(asset->getEntities(), asset->getEntityCount());
        entry.inScene = true;
    }
    auto [ins, ok] = entries_.emplace(uuid, std::move(entry));
    return &ins->second;
}

void GltfManager::syncAndAnimate(const Scene &scene, float dt) {
    if (!engine_ || !scene_)
        return;

    if (resourceLoader_)
        resourceLoader_->asyncUpdateLoad();

    std::unordered_set<std::uint64_t> seen;
    auto &tm = engine_->getTransformManager();

    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        const auto *gm = e.tryGet<GltfModelComponent>();
        if (!gm || gm->path.empty())
            continue;

        seen.insert(e.id());
        LoadedEntry *entry = loadOrGet(e.id(), gm->path);
        if (!entry || !entry->asset)
            continue;

        if (!entry->inScene) {
            scene_->addEntities(entry->asset->getEntities(), entry->asset->getEntityCount());
            entry->inScene = true;
        }

        // Apply SOS WorldTransform to glTF root entity
        WorldTransform wt = scene.worldTransform(e, scene.interpolateTransforms);
        auto rootEnt = entry->asset->getRoot();
        auto ti = tm.getInstance(rootEnt);
        if (ti)
            tm.setTransform(ti, toFilMat4(wt));

        // Step animation if available
        if (auto *inst = entry->asset->getInstance()) {
            if (auto *anim = inst->getAnimator()) {
                const std::size_t clipCount = anim->getAnimationCount();
                if (clipCount > 0 && gm->activeClip >= 0 &&
                    std::size_t(gm->activeClip) < clipCount) {
                    const float dur = anim->getAnimationDuration(std::size_t(gm->activeClip));
                    float t = gm->time;
                    if (gm->playing && dur > 1e-4f) {
                        t += dt * gm->speed;
                        if (gm->loop)
                            t = std::fmod(std::max(0.0f, t), dur);
                        else
                            t = std::clamp(t, 0.0f, dur);
                        const_cast<GltfModelComponent *>(gm)->time = t;
                    }
                    anim->applyAnimation(std::size_t(gm->activeClip), t);
                    anim->updateBoneMatrices();
                }
            }
        }
    }

    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!seen.count(it->first)) {
            destroyEntry(it->second);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<std::string> GltfManager::animationNames(const std::string &path) const {
    std::vector<std::string> out;
    for (const auto &[id, entry] : entries_) {
        if (entry.path == path && entry.asset) {
            if (auto *inst = entry.asset->getInstance()) {
                if (auto *anim = inst->getAnimator()) {
                    const std::size_t n = anim->getAnimationCount();
                    out.reserve(n);
                    for (std::size_t i = 0; i < n; ++i)
                        out.emplace_back(anim->getAnimationName(i));
                    break;
                }
            }
        }
    }
    return out;
}

void GltfManager::accumulateStats(std::uint32_t &drawCalls, std::uint32_t &triangles) const {
    (void)triangles;
    if (!engine_)
        return;
    const auto &rm = engine_->getRenderableManager();
    for (const auto &[id, entry] : entries_) {
        if (!entry.inScene || !entry.asset)
            continue;
        const auto *inst = entry.asset->getInstance();
        if (!inst)
            continue;
        const std::size_t n = entry.asset->getEntityCount();
        const utils::Entity *ents = inst->getEntities();
        for (std::size_t i = 0; i < n; ++i) {
            auto ri = rm.getInstance(ents[i]);
            if (ri.isValid()) {
                drawCalls += std::uint32_t(rm.getPrimitiveCount(ri));
                // Filament's RenderableManager does not expose per-primitive index count directly;
                // count draw calls accurately without guessing glTF triangle counts.
            }
        }
    }
}

} // namespace sos
