#include "editor/AssetActions.hpp"
#include "assets/AssetPaths.hpp"
#include "scene/SceneSerializer.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

namespace sos::editor {
namespace {

std::string sanitizeName(std::string_view raw, std::string_view fallback) {
    std::string out;
    for (char c : raw) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
            out.push_back(c);
        else if (c == ' ')
            out.push_back('_');
    }
    return out.empty() ? std::string(fallback) : out;
}

double snapVal(double v, double step) {
    return step > 1e-6 ? std::round(v / step) * step : v;
}

} // namespace

namespace AssetActions {

Vec3 computeViewportDropPosition(const Scene &scene, const ViewportPicker &picker,
                                 const EditorCamera &cam, double localX, double localY,
                                 const FrameSize &vpFrame, bool snapEnabled, float snapStep) {
    Ray r = cam.screenToWorldRay(localX, localY, vpFrame);
    Vec3 pos{0.0, 0.0, 0.0};
    auto hit = picker.pick(scene, cam, localX, localY, vpFrame);
    if (hit.entityId != 0 && !hit.isIcon && hit.distance > 0.05 && hit.distance < 200.0) {
        pos = r.origin + r.direction * float(hit.distance);
    } else if (std::abs(r.direction.y) > 1e-5) {
        double t = -r.origin.y / r.direction.y;
        if (t > 0.05 && t < 200.0)
            pos = r.origin + r.direction * float(t);
        else
            pos = cam.pivot();
    } else {
        pos = cam.pivot();
    }
    if (snapEnabled && snapStep > 1e-5f) {
        pos.x = snapVal(pos.x, double(snapStep));
        pos.z = snapVal(pos.z, double(snapStep));
    }
    return pos;
}

std::uint64_t spawnModelAsset(Scene &scene, UndoStack &undo, EditorState &state,
                              const ProjectWorkspace &ws, AssetCache &assets,
                              std::string_view relPath, Vec3 spawnPos, std::uint64_t parentId) {
    auto fullPath = ws.resolvePath(relPath);
    std::string ext = AssetPaths::pathToUtf8(fullPath.extension());
    for (char &c : ext)
        c = char(std::tolower(static_cast<unsigned char>(c)));

    std::string relNorm = ws.makeRelative(AssetPaths::pathToUtf8(fullPath));
    std::string name = AssetPaths::pathToUtf8(fullPath.stem());
    if (name.empty())
        name = "Model";

    Entity root;
    if (ext == ".glb" || ext == ".gltf") {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(fullPath, ec))
            return 0;
        root = scene.spawn(name, spawnPos);
        root.emplace<GltfModelComponent>(GltfModelComponent{relNorm, 0, true, true, 1.0f, 0.0f});
    } else {
        auto res = assets.model(fullPath);
        if (!res || !res.value)
            return 0;
        root = res.value->spawnInto(scene, name, spawnPos, relNorm);
    }

    std::uint64_t rootId = root.uuid();
    if (parentId != 0 && scene.find(parentId)) {
        try {
            root.setParent(parentId);
            state.expandedNodes.insert(parentId);
        } catch (...) {
        }
    }
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, rootId, ws.rootDir());
    if (state.mode == EditorMode::Edit) {
        undo.pushAlreadyExecuted(std::make_unique<CreateEntityCommand>(
            "Spawn " + name, std::move(sub), rootId, parentId, ws.serializeOptions(&assets, true)));
    }
    state.selectedId = rootId;
    return rootId;
}

std::uint64_t instantiatePrefabAsset(Scene &scene, UndoStack &undo, EditorState &state,
                                     const ProjectWorkspace &ws, AssetCache &assets,
                                     std::string_view relPath, Vec3 spawnPos,
                                     std::uint64_t parentId) {
    auto full = ws.resolveUtf8(relPath);
    auto opt = ws.serializeOptions(&assets, false);
    std::uint64_t rootId =
        SceneSerializer::instantiatePrefabFile(full, scene, parentId, spawnPos, opt);
    if (rootId == 0)
        return 0;
    Entity rootEnt = scene.find(rootId);
    std::string name = rootEnt ? rootEnt.name() : "Prefab";
    std::string sub = SceneSerializer::serializeEntitySubtree(scene, rootId, ws.rootDir());
    if (state.mode == EditorMode::Edit) {
        undo.pushAlreadyExecuted(std::make_unique<CreateEntityCommand>(
            "Instantiate " + name, std::move(sub), rootId, parentId,
            ws.serializeOptions(&assets, true)));
    }
    state.selectedId = rootId;
    return rootId;
}

std::string saveSelectionAsPrefab(const Scene &scene, const ProjectWorkspace &ws,
                                  std::uint64_t entityId, std::string_view customName) {
    Entity e = scene.find(entityId);
    if (!e || !ws.isOpen())
        return {};
    std::string base = sanitizeName(customName.empty() ? std::string_view(e.name()) : customName,
                                    "Prefab");
    std::string rel = ws.manifest().prefabsDir + "/" + base + ".sosprefab.json";
    if (!SceneSerializer::savePrefabFile(ws.resolveUtf8(rel), scene, entityId, ws.rootDir()))
        return {};
    return rel;
}

std::string createMaterialAsset(const ProjectWorkspace &ws, std::string_view name,
                                int presetIndex) {
    if (!ws.isOpen())
        return {};
    std::string base = sanitizeName(name, "NewMaterial");
    std::string rel = ws.manifest().materialsDir + "/" + base + ".sosmat.json";
    std::error_code ec;
    for (int n = 1; std::filesystem::exists(ws.resolvePath(rel), ec) && n < 999; ++n)
        rel = ws.manifest().materialsDir + "/" + base + "_" + std::to_string(n) + ".sosmat.json";

    std::shared_ptr<MaterialAsset> mat;
    switch (presetIndex) {
    case 1: mat = MaterialAsset::stone(); break;
    case 2: mat = MaterialAsset::grass(); break;
    case 3: mat = MaterialAsset::metal(); break;
    case 4: mat = MaterialAsset::water(); break;
    case 5: mat = MaterialAsset::glass(); break;
    case 6: mat = MaterialAsset::hologram(); break;
    default: mat = std::make_shared<MaterialAsset>(); break;
    }
    mat->sourcePath = rel;
    if (!SceneSerializer::saveMaterialFile(ws.resolveUtf8(rel), *mat, ws.rootDir()))
        return {};
    return rel;
}

std::string saveEntityMaterialAsAsset(const Scene &scene, const ProjectWorkspace &ws,
                                      std::uint64_t entityId, std::string_view name) {
    Entity e = scene.find(entityId);
    const auto *mp = e.tryGet<MeshComponent>();
    if (!e || !mp || !mp->material || !ws.isOpen())
        return {};
    std::string base = sanitizeName(name.empty() ? (e.name() + "_Mat") : std::string(name), "Mat");
    std::string rel = ws.manifest().materialsDir + "/" + base + ".sosmat.json";
    MaterialAsset copy = *mp->material;
    copy.sourcePath = rel;
    if (!SceneSerializer::saveMaterialFile(ws.resolveUtf8(rel), copy, ws.rootDir()))
        return {};
    return rel;
}

bool applyMaterialAssetToEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                const ProjectWorkspace &ws, AssetCache &assets,
                                std::uint64_t entityId, std::string_view relMatPath) {
    Entity e = scene.find(entityId);
    auto *mp = e.tryGet<MeshComponent>();
    if (!e || !mp)
        return false;
    auto opt = ws.serializeOptions(&assets, false);
    auto mat = SceneSerializer::loadMaterialFile(ws.resolveUtf8(relMatPath), opt);
    if (!mat)
        return false;
    std::string before = SceneSerializer::serializeEntity(e, ws.rootDir());
    mp->material = mat;
    std::string after = SceneSerializer::serializeEntity(e, ws.rootDir());
    if (state.mode == EditorMode::Edit && before != after) {
        undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
            "Apply Material", entityId, std::move(before), std::move(after), opt));
    }
    return true;
}

bool assignTextureToMaterialSlot(Scene &scene, UndoStack &undo, EditorState &state,
                                 const ProjectWorkspace &ws, AssetCache &assets,
                                 std::uint64_t entityId, MaterialTextureSlot slot,
                                 std::string_view relTexPath) {
    Entity e = scene.find(entityId);
    auto *mp = e.tryGet<MeshComponent>();
    if (!e || !mp)
        return false;
    std::string before = SceneSerializer::serializeEntity(e, ws.rootDir());
    auto mat = mp->material ? std::make_shared<MaterialAsset>(*mp->material)
                            : std::make_shared<MaterialAsset>();
    TextureImagePtr tex;
    if (!relTexPath.empty()) {
        const bool srgb =
            (slot == MaterialTextureSlot::Albedo || slot == MaterialTextureSlot::Emissive);
        auto res = assets.texture(ws.resolvePath(relTexPath), srgb, true);
        if (!res || !res.value)
            return false;
        auto mut = std::const_pointer_cast<TextureImage>(res.value);
        mut->sourcePath = ws.makeRelative(relTexPath);
        tex = res.value;
    }
    switch (slot) {
    case MaterialTextureSlot::Albedo: mat->customAlbedo = tex; break;
    case MaterialTextureSlot::Normal: mat->customNormal = tex; break;
    case MaterialTextureSlot::Height:
        mat->customHeight = tex;
        if (tex && mat->heightScale <= 0.f)
            mat->heightScale = 0.03f;
        break;
    case MaterialTextureSlot::Roughness: mat->customRoughness = tex; break;
    case MaterialTextureSlot::Ao: mat->customAo = tex; break;
    case MaterialTextureSlot::Emissive: mat->customEmissive = tex; break;
    }
    mp->material = mat;
    std::string after = SceneSerializer::serializeEntity(e, ws.rootDir());
    if (state.mode == EditorMode::Edit && before != after) {
        undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
            "Assign Texture", entityId, std::move(before), std::move(after),
            ws.serializeOptions(&assets, false)));
    }
    return true;
}

bool assignAudioToEntity(Scene &scene, UndoStack &undo, EditorState &state,
                         const ProjectWorkspace &ws, AssetCache &assets, std::uint64_t entityId,
                         std::string_view relAudioPath) {
    Entity e = scene.find(entityId);
    if (!e)
        return false;
    std::string before = SceneSerializer::serializeEntity(e, ws.rootDir());
    std::string relNorm;
    if (!relAudioPath.empty()) {
        std::error_code ec;
        if (!std::filesystem::exists(ws.resolvePath(relAudioPath), ec))
            return false;
        relNorm = ws.makeRelative(relAudioPath);
    }
    auto &as = e.has<AudioSourceComponent>() ? e.get<AudioSourceComponent>()
                                             : e.emplace<AudioSourceComponent>();
    as.clipPath = relNorm;
    std::string after = SceneSerializer::serializeEntity(e, ws.rootDir());
    if (state.mode == EditorMode::Edit && before != after) {
        undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
            "Assign Audio Clip", entityId, std::move(before), std::move(after),
            ws.serializeOptions(&assets, false)));
    }
    return true;
}

} // namespace AssetActions
} // namespace sos::editor
