#include "render/GltfManager.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "core/Log.hpp"
#include "core/Profile.hpp"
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
#include <utils/NameComponentManager.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace sos {
namespace {
constexpr std::size_t kMaxGltfFileBytes = 64ull * 1024ull * 1024ull;
} // namespace

GltfManager::~GltfManager() {
    clear();
}

std::string GltfManager::normalizePathKey(const std::string &path) {
    if (path.empty())
        return {};
    std::filesystem::path fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    auto canon = std::filesystem::weakly_canonical(fsPath, ec);
    return AssetPaths::pathToUtf8(ec ? fsPath.lexically_normal() : canon);
}

void GltfManager::init(filament::Engine *engine, filament::Scene *scene) {
    clear();
    engine_ = engine;
    scene_ = scene;
    if (!engine_)
        return;

    nameManager_ = new utils::NameComponentManager(utils::EntityManager::get());

    matProvider_ = filament::gltfio::createUbershaderProvider(
        engine_, UBERARCHIVE_DEFAULT_DATA, UBERARCHIVE_DEFAULT_SIZE);

    filament::gltfio::AssetConfiguration ac{};
    ac.engine = engine_;
    ac.materials = matProvider_;
    ac.names = nameManager_;
    assetLoader_ = filament::gltfio::AssetLoader::create(ac);

    filament::gltfio::ResourceConfiguration rc{};
    rc.engine = engine_;
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    rc.gltfPath = "";
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
    rc.normalizeSkinningWeights = true;
    resourceLoader_ = new filament::gltfio::ResourceLoader(rc);
    stbProvider_ = filament::gltfio::createStbProvider(engine_);
    ktxProvider_ = filament::gltfio::createKtx2Provider(engine_);
    resourceLoader_->addTextureProvider("image/png", stbProvider_);
    resourceLoader_->addTextureProvider("image/jpeg", stbProvider_);
    resourceLoader_->addTextureProvider("image/ktx2", ktxProvider_);
}

void GltfManager::releaseEntityInstance(std::uint64_t uuid, InstanceEntry &entry) {
    (void)uuid;
    if (!entry.instance)
        return;

    auto *inst = entry.instance;
    if (scene_ && entry.inScene) {
        scene_->removeEntities(inst->getEntities(), inst->getEntityCount());
        entry.inScene = false;
    }

    filEntityToUuid_.erase(inst->getRoot().getId());
    const utils::Entity *ents = inst->getEntities();
    const std::size_t n = inst->getEntityCount();
    for (std::size_t i = 0; i < n; ++i)
        filEntityToUuid_.erase(ents[i].getId());

    if (auto tIt = templates_.find(entry.pathKey); tIt != templates_.end()) {
        tIt->second.freeInstances.push_back(inst);
    }
    entry.instance = nullptr;
}

void GltfManager::pruneUnusedTemplates() {
    for (auto it = templates_.begin(); it != templates_.end();) {
        TemplateAsset &tmpl = it->second;
        if (tmpl.freeInstances.size() == tmpl.allInstances.size()) {
            if (tmpl.asset && assetLoader_) {
                if (scene_) {
                    for (auto *inst : tmpl.allInstances) {
                        if (inst)
                            scene_->removeEntities(inst->getEntities(), inst->getEntityCount());
                    }
                }
                assetLoader_->destroyAsset(tmpl.asset);
                tmpl.asset = nullptr;
            }
            it = templates_.erase(it);
        } else {
            ++it;
        }
    }
}

void GltfManager::clear() {
    for (auto &[id, e] : entries_)
        releaseEntityInstance(id, e);
    entries_.clear();
    filEntityToUuid_.clear();

    for (auto &[key, tmpl] : templates_) {
        if (tmpl.asset) {
            if (scene_) {
                for (auto *inst : tmpl.allInstances) {
                    if (inst)
                        scene_->removeEntities(inst->getEntities(), inst->getEntityCount());
                }
            }
            if (assetLoader_)
                assetLoader_->destroyAsset(tmpl.asset);
            tmpl.asset = nullptr;
        }
    }
    templates_.clear();
    failedPaths_.clear();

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
    if (nameManager_) {
        delete nameManager_;
        nameManager_ = nullptr;
    }
    scene_ = nullptr;
    engine_ = nullptr;
}

GltfManager::TemplateAsset *GltfManager::loadOrGetTemplate(const std::string &rawPath,
                                                           const std::string &pathKey) {
    if (!assetLoader_ || !resourceLoader_ || rawPath.empty() || pathKey.empty())
        return nullptr;

    if (auto it = templates_.find(pathKey); it != templates_.end())
        return &it->second;

    if (failedPaths_.count(pathKey) > 0)
        return nullptr;

    const std::filesystem::path fsPath = AssetPaths::utf8ToPath(rawPath);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec) || ec) {
        Log::warn("GltfManager: could not open glTF/GLB '" + rawPath + "'");
        failedPaths_.insert(pathKey);
        return nullptr;
    }
    const auto fsz = std::filesystem::file_size(fsPath, ec);
    if (ec || fsz == 0 || fsz > kMaxGltfFileBytes) {
        Log::warn("GltfManager: invalid size or exceeds 64 MB cap for '" + rawPath + "'");
        failedPaths_.insert(pathKey);
        return nullptr;
    }

    std::ifstream in(fsPath, std::ios::binary);
    if (!in) {
        Log::warn("GltfManager: could not open glTF/GLB '" + rawPath + "'");
        failedPaths_.insert(pathKey);
        return nullptr;
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fsz));
    if (!in.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(fsz))) {
        Log::warn("GltfManager: failed reading glTF/GLB '" + rawPath + "'");
        failedPaths_.insert(pathKey);
        return nullptr;
    }

    filament::gltfio::FilamentInstance *firstInst = nullptr;
    filament::gltfio::FilamentAsset *asset = assetLoader_->createInstancedAsset(
        bytes.data(), static_cast<std::uint32_t>(bytes.size()), &firstInst, 1);
    if (!asset || !firstInst) {
        Log::warn("GltfManager: failed to parse glTF/GLB '" + rawPath + "'");
        if (asset)
            assetLoader_->destroyAsset(asset);
        failedPaths_.insert(pathKey);
        return nullptr;
    }

    // Validate all external URIs against the model's directory before loading resources from disk.
    const std::filesystem::path baseDir = fsPath.parent_path();
    const char *const *uris = asset->getResourceUris();
    const std::size_t uriCount = asset->getResourceUriCount();
    for (std::size_t i = 0; i < uriCount; ++i) {
        if (!uris || !uris[i] || uris[i][0] == '\0')
            continue;
        std::string_view uri(uris[i]);
        if (uri.rfind("data:", 0) == 0)
            continue;
        if (!AssetPaths::resolveWithin(baseDir, uri, true).has_value()) {
            Log::warn("GltfManager: rejected unsafe external URI '" + std::string(uri) + "' in '" +
                      rawPath + "'");
            assetLoader_->destroyAsset(asset);
            failedPaths_.insert(pathKey);
            return nullptr;
        }
    }

    const std::string resolvedUtf8 = AssetPaths::pathToUtf8(fsPath);
    filament::gltfio::ResourceConfiguration rc{};
    rc.engine = engine_;
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    rc.gltfPath = resolvedUtf8.c_str();
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
    rc.normalizeSkinningWeights = true;
    resourceLoader_->setConfiguration(rc);

    if (!resourceLoader_->loadResources(asset)) {
        Log::warn("GltfManager: failed to load resources for '" + rawPath + "'");
        resourceLoader_->evictResourceData();
        assetLoader_->destroyAsset(asset);
        failedPaths_.insert(pathKey);
        return nullptr;
    }
    resourceLoader_->evictResourceData();

    TemplateAsset tmpl;
    tmpl.pathKey = pathKey;
    tmpl.asset = asset;
    tmpl.allInstances.push_back(firstInst);
    tmpl.freeInstances.push_back(firstInst);

    const utils::Entity *firstEnts = firstInst->getEntities();
    const std::size_t firstCount = firstInst->getEntityCount();
    tmpl.nodeNames.resize(firstCount);
    for (std::size_t i = 0; i < firstCount; ++i) {
        const char *nm = nullptr;
        if (nameManager_) {
            auto ni = nameManager_->getInstance(firstEnts[i]);
            if (ni.isValid())
                nm = nameManager_->getName(ni);
        }
        if (!nm)
            nm = asset->getName(firstEnts[i]);
        if (nm)
            tmpl.nodeNames[i] = nm;
    }

    if (auto *anim = firstInst->getAnimator()) {
        const std::size_t n = anim->getAnimationCount();
        tmpl.clipNames.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const char *cname = anim->getAnimationName(i);
            tmpl.clipNames.emplace_back(cname ? cname : "");
        }
    }

    if (auto geom = ModelLoader::extractGltfGeometry(resolvedUtf8); geom && geom->valid) {
        tmpl.triangleCount = static_cast<std::uint32_t>(geom->indices.size() / 3);
    }

    auto [ins, ok] = templates_.emplace(pathKey, std::move(tmpl));
    return &ins->second;
}

GltfManager::InstanceEntry *GltfManager::acquireEntityInstance(std::uint64_t uuid,
                                                               const std::string &rawPath) {
    if (!assetLoader_ || !resourceLoader_ || rawPath.empty())
        return nullptr;

    const std::string pathKey = normalizePathKey(rawPath);
    if (pathKey.empty())
        return nullptr;

    auto it = entries_.find(uuid);
    if (it != entries_.end()) {
        if (it->second.pathKey == pathKey && it->second.instance != nullptr)
            return &it->second;
        releaseEntityInstance(uuid, it->second);
        entries_.erase(it);
    }

    TemplateAsset *tmpl = loadOrGetTemplate(rawPath, pathKey);
    if (!tmpl || !tmpl->asset)
        return nullptr;

    filament::gltfio::FilamentInstance *inst = nullptr;
    if (!tmpl->freeInstances.empty()) {
        inst = tmpl->freeInstances.back();
        tmpl->freeInstances.pop_back();
    } else {
        inst = assetLoader_->createInstance(tmpl->asset);
        if (!inst) {
            Log::warn("GltfManager: failed to create instance for '" + rawPath + "'");
            return nullptr;
        }
        tmpl->allInstances.push_back(inst);
    }

    InstanceEntry entry;
    entry.pathKey = pathKey;
    entry.instance = inst;
    entry.inScene = false;

    filEntityToUuid_[inst->getRoot().getId()] = uuid;
    const utils::Entity *ents = inst->getEntities();
    const std::size_t n = inst->getEntityCount();
    for (std::size_t i = 0; i < n; ++i)
        filEntityToUuid_[ents[i].getId()] = uuid;

    auto [ins, ok] = entries_.emplace(uuid, std::move(entry));
    return &ins->second;
}

void GltfManager::syncAndAnimate(const Scene &scene, float dt) {
    SOS_PROFILE_SCOPE_N("GltfManager::syncAndAnimate");
    if (!engine_ || !scene_)
        return;

    if (resourceLoader_)
        resourceLoader_->asyncUpdateLoad();

    std::unordered_set<std::uint64_t> seen;
    auto &tm = engine_->getTransformManager();
    auto &rm = engine_->getRenderableManager();

    for (const auto &e : scene.entities()) {
        if (!e.active())
            continue;
        const auto *gm = e.tryGet<GltfModelComponent>();
        if (!gm || gm->path.empty())
            continue;

        seen.insert(e.id());
        InstanceEntry *entry = acquireEntityInstance(e.id(), gm->path);
        if (!entry || !entry->instance)
            continue;

        auto *inst = entry->instance;

        if (!gm->visible) {
            if (entry->inScene) {
                scene_->removeEntities(inst->getEntities(), inst->getEntityCount());
                entry->inScene = false;
            }
            continue;
        }

        if (!entry->inScene) {
            scene_->addEntities(inst->getEntities(), inst->getEntityCount());
            entry->inScene = true;
            entry->castsShadowSynced = false;
        }

        if (!entry->castsShadowSynced || entry->castsShadow != gm->castsShadow) {
            const utils::Entity *ents = inst->getEntities();
            const std::size_t n = inst->getEntityCount();
            for (std::size_t i = 0; i < n; ++i) {
                auto ri = rm.getInstance(ents[i]);
                if (ri.isValid())
                    rm.setCastShadows(ri, gm->castsShadow);
            }
            entry->castsShadow = gm->castsShadow;
            entry->castsShadowSynced = true;
        }

        // Apply SOS WorldTransform to this instance's root entity
        const WorldTransform wt = scene.worldTransform(e, scene.interpolateTransforms);
        const utils::Entity rootEnt = inst->getRoot();
        if (auto ti = tm.getInstance(rootEnt); ti.isValid())
            tm.setTransform(ti, toFilMat4(wt));

        // Step animation using internal runtime state (zero const_cast on const Scene&)
        if (auto *anim = inst->getAnimator()) {
            const std::size_t clipCount = anim->getAnimationCount();
            if (clipCount > 0) {
                auto &rt = entry->anim;
                if (!rt.hasInitialized) {
                    rt.hasInitialized = true;
                    rt.clip = gm->activeClip;
                    rt.time = gm->time;
                    rt.lastExternalClip = gm->activeClip;
                    rt.lastExternalTime = gm->time;
                    if (gm->previousClip >= 0 && std::size_t(gm->previousClip) < clipCount &&
                        gm->blendDuration > 1e-5f && gm->blendElapsed < gm->blendDuration) {
                        rt.prevClip = gm->previousClip;
                        rt.prevTime = gm->previousTime;
                        rt.blendDuration = gm->blendDuration;
                        rt.blendElapsed = gm->blendElapsed;
                    }
                } else if (gm->activeClip != rt.lastExternalClip) {
                    if (gm->blendDuration > 1e-5f && rt.clip >= 0 &&
                        std::size_t(rt.clip) < clipCount) {
                        rt.prevClip = rt.clip;
                        rt.prevTime = rt.time;
                        rt.blendDuration = gm->blendDuration;
                        rt.blendElapsed = 0.0f;
                    } else {
                        rt.prevClip = -1;
                        rt.blendDuration = 0.0f;
                        rt.blendElapsed = 0.0f;
                    }
                    rt.clip = gm->activeClip;
                    rt.time = gm->time;
                    rt.lastExternalClip = gm->activeClip;
                    rt.lastExternalTime = gm->time;
                } else if (std::abs(gm->time - rt.lastExternalTime) > 1e-5f) {
                    rt.time = gm->time;
                    rt.lastExternalTime = gm->time;
                }

                if (rt.clip >= 0 && std::size_t(rt.clip) < clipCount) {
                    const float dur = anim->getAnimationDuration(std::size_t(rt.clip));
                    if (gm->playing && dur > 1e-4f) {
                        rt.time += dt * gm->speed;
                        if (gm->loop)
                            rt.time = std::fmod(std::max(0.0f, rt.time), dur);
                        else
                            rt.time = std::clamp(rt.time, 0.0f, dur);
                    }

                    bool crossfading = false;
                    if (rt.prevClip >= 0 && std::size_t(rt.prevClip) < clipCount &&
                        rt.blendDuration > 1e-5f) {
                        rt.blendElapsed += std::max(0.0f, dt);
                        if (rt.blendElapsed < rt.blendDuration) {
                            const float prevDur =
                                anim->getAnimationDuration(std::size_t(rt.prevClip));
                            if (gm->playing && prevDur > 1e-4f) {
                                rt.prevTime += dt * gm->speed;
                                if (gm->loop)
                                    rt.prevTime = std::fmod(std::max(0.0f, rt.prevTime), prevDur);
                                else
                                    rt.prevTime = std::clamp(rt.prevTime, 0.0f, prevDur);
                            }
                            const float alpha =
                                std::clamp(rt.blendElapsed / rt.blendDuration, 0.0f, 1.0f);
                            anim->applyAnimation(std::size_t(rt.clip), rt.time);
                            anim->applyCrossFade(std::size_t(rt.prevClip), rt.prevTime, alpha);
                            crossfading = true;
                        } else {
                            rt.prevClip = -1;
                        }
                    }
                    if (!crossfading)
                        anim->applyAnimation(std::size_t(rt.clip), rt.time);
                    anim->updateBoneMatrices();
                }
            }
        }
    }

    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!seen.count(it->first)) {
            releaseEntityInstance(it->first, it->second);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
    pruneUnusedTemplates();
}

std::vector<std::string> GltfManager::animationNames(const std::string &path) const {
    const std::string key = normalizePathKey(path);
    if (auto it = templates_.find(key); it != templates_.end())
        return it->second.clipNames;
    return {};
}

void GltfManager::accumulateStats(std::uint32_t &drawCalls, std::uint32_t &triangles) const {
    if (!engine_)
        return;
    const auto &rm = engine_->getRenderableManager();
    for (const auto &[id, entry] : entries_) {
        if (!entry.inScene || !entry.instance)
            continue;
        const std::size_t n = entry.instance->getEntityCount();
        const utils::Entity *ents = entry.instance->getEntities();
        for (std::size_t i = 0; i < n; ++i) {
            auto ri = rm.getInstance(ents[i]);
            if (ri.isValid())
                drawCalls += static_cast<std::uint32_t>(rm.getPrimitiveCount(ri));
        }
        if (auto tIt = templates_.find(entry.pathKey); tIt != templates_.end())
            triangles += tIt->second.triangleCount;
    }
}

std::size_t GltfManager::templateCount() const {
    return templates_.size();
}

std::size_t GltfManager::activeInstanceCount() const {
    return entries_.size();
}

void GltfManager::invalidatePath(const std::string &path) {
    const std::string key = normalizePathKey(path);
    if (!key.empty())
        failedPaths_.erase(key);
}

void GltfManager::clearFailedCache() {
    failedPaths_.clear();
}

std::optional<WorldTransform> GltfManager::getBoneWorldTransform(std::uint64_t entityUuid,
                                                                 const std::string &boneName) const {
    if (!engine_ || boneName.empty())
        return std::nullopt;
    auto it = entries_.find(entityUuid);
    if (it == entries_.end() || !it->second.instance)
        return std::nullopt;

    const auto *inst = it->second.instance;
    const utils::Entity *ents = inst->getEntities();
    const std::size_t n = inst->getEntityCount();
    const TemplateAsset *tmpl = nullptr;
    if (auto tIt = templates_.find(it->second.pathKey); tIt != templates_.end())
        tmpl = &tIt->second;

    utils::Entity target{};
    for (std::size_t i = 0; i < n; ++i) {
        const char *nm = nullptr;
        if (nameManager_) {
            auto ni = nameManager_->getInstance(ents[i]);
            if (ni.isValid())
                nm = nameManager_->getName(ni);
        }
        if (!nm && tmpl && i < tmpl->nodeNames.size() && !tmpl->nodeNames[i].empty())
            nm = tmpl->nodeNames[i].c_str();
        if (nm && boneName == nm) {
            target = ents[i];
            break;
        }
    }
    if (target.isNull())
        return std::nullopt;

    const auto &tm = engine_->getTransformManager();
    auto ti = tm.getInstance(target);
    if (!ti.isValid())
        return std::nullopt;

    const filament::math::mat4f &m = tm.getWorldTransform(ti);
    WorldTransform wt;
    wt.col0 = {m[0][0], m[0][1], m[0][2]};
    wt.col1 = {m[1][0], m[1][1], m[1][2]};
    wt.col2 = {m[2][0], m[2][1], m[2][2]};
    wt.position = {m[3][0], m[3][1], m[3][2]};
    return wt;
}

std::vector<std::string> GltfManager::boneNames(std::uint64_t entityUuid) const {
    std::vector<std::string> out;
    auto it = entries_.find(entityUuid);
    if (it == entries_.end() || !it->second.instance)
        return out;

    const auto *inst = it->second.instance;
    const utils::Entity *ents = inst->getEntities();
    const std::size_t n = inst->getEntityCount();
    const TemplateAsset *tmpl = nullptr;
    if (auto tIt = templates_.find(it->second.pathKey); tIt != templates_.end())
        tmpl = &tIt->second;

    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const char *nm = nullptr;
        if (nameManager_) {
            auto ni = nameManager_->getInstance(ents[i]);
            if (ni.isValid())
                nm = nameManager_->getName(ni);
        }
        if (!nm && tmpl && i < tmpl->nodeNames.size() && !tmpl->nodeNames[i].empty())
            nm = tmpl->nodeNames[i].c_str();
        if (nm && nm[0] != '\0')
            out.emplace_back(nm);
    }
    return out;
}

std::uint64_t GltfManager::entityUuidForRenderable(std::uint32_t filEntityId) const {
    auto it = filEntityToUuid_.find(filEntityId);
    return it != filEntityToUuid_.end() ? it->second : 0;
}

} // namespace sos
