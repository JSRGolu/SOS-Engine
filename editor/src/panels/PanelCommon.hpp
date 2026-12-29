#pragma once
#include "ai/NavAgentComponent.hpp"
#include "editor/AssetDatabase.hpp"
#include "editor/EditorPanels.hpp"
#include "game/UiContext.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/SceneSerializer.hpp"
#include <array>
#include <cctype>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace sos::editor::panel_detail {

inline float uiTextScale(const UiTheme &th, float bitmapFallback) {
    return th.font ? 1.0f : bitmapFallback;
}

inline bool containsCaseInsensitive(std::string_view hay, std::string_view needle) {
    if (needle.empty())
        return true;
    auto lower = [](unsigned char c) { return char(std::tolower(c)); };
    for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (lower(static_cast<unsigned char>(hay[i + j])) !=
                lower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

inline bool isDescendantOf(const Scene &scene, std::uint64_t candidateId,
                           std::uint64_t ancestorId) {
    for (Entity cur = scene.find(candidateId); cur;
         cur = cur.parentId() ? scene.find(cur.parentId()) : Entity{}) {
        if (cur.id() == ancestorId)
            return true;
        if (cur.parentId() == 0)
            break;
    }
    return false;
}

inline std::string entityBadgeLabel(const Entity &e) {
    const char *tag = "[E] ";
    if (const auto *pl = e.tryGet<PointLightComponent>())
        tag = pl->isSpot() ? "[S] " : "[L] ";
    else if (e.has<GltfModelComponent>())
        tag = "[GLTF] ";
    else if (e.has<CharacterControllerComponent>())
        tag = "[CC] ";
    else if (e.has<NavAgentComponent>())
        tag = "[NAV] ";
    else if (e.has<CameraComponent>())
        tag = "[CAM] ";
    else if (e.has<SkyboxComponent>())
        tag = "[SKY] ";
    else if (e.has<ParticleEmitterComponent>())
        tag = "[FX] ";
    else if (e.has<TrailComponent>())
        tag = "[TR] ";
    else if (e.has<TerrainComponent>())
        tag = "[T] ";
    else if (e.has<AudioSourceComponent>())
        tag = "[A] ";
    else if (e.has<MeshComponent>())
        tag = "[M] ";
    std::string out = std::string(tag) + e.name();
    if (!e.active())
        out += " (Off)";
    return out;
}

inline int detectPrimitiveIndex(const MeshComponent &m) {
    if (m.sourceTag == "sphere" || m.asset == PrimitiveFactory::createSphere())
        return 1;
    if (m.sourceTag == "plane" || m.asset == PrimitiveFactory::createPlane())
        return 2;
    if (m.sourceTag == "cylinder" || m.asset == PrimitiveFactory::createCylinder())
        return 3;
    return 0;
}

inline void assignPrimitive(MeshComponent &m, int idx) {
    switch (idx) {
    case 1:
        m.asset = PrimitiveFactory::createSphere();
        m.sourceTag = "sphere";
        break;
    case 2:
        m.asset = PrimitiveFactory::createPlane();
        m.sourceTag = "plane";
        break;
    case 3:
        m.asset = PrimitiveFactory::createCylinder();
        m.sourceTag = "cylinder";
        break;
    default:
        m.asset = PrimitiveFactory::createCube();
        m.sourceTag = "cube";
        break;
    }
}

inline std::shared_ptr<MaterialAsset> cloneMaterial(const MaterialPtr &src) {
    return src ? std::make_shared<MaterialAsset>(*src) : std::make_shared<MaterialAsset>();
}

inline Vec3 assetKindColor(AssetKind k) {
    switch (k) {
    case AssetKind::Folder: return {0.82, 0.68, 0.28};
    case AssetKind::Model: return {0.32, 0.68, 0.96};
    case AssetKind::Texture: return {0.34, 0.84, 0.56};
    case AssetKind::Material: return {0.88, 0.44, 0.82};
    case AssetKind::Audio: return {0.96, 0.62, 0.26};
    case AssetKind::Scene: return {0.94, 0.82, 0.32};
    case AssetKind::Prefab: return {0.42, 0.88, 0.92};
    case AssetKind::UiDoc: return {0.72, 0.56, 0.96};
    default: return {0.62, 0.68, 0.74};
    }
}

inline std::string shortFileName(std::string_view p) {
    if (p.empty())
        return "None";
    auto s = p.find_last_of("/\\");
    return std::string(s == std::string_view::npos ? p : p.substr(s + 1));
}

inline bool drawPhysicsLayerMask(UiContext &ui, std::string_view pfx, std::uint32_t &layer,
                                 std::uint32_t &mask) {
    bool changed = false;
    static constexpr std::array<std::string_view, 8> kLayerNames{
        "Default", "World", "Player", "Enemy", "Projectile", "Trigger", "CameraBlock", "None"};
    static constexpr std::uint32_t kLayerVals[8] = {
        PhysicsLayer::Default, PhysicsLayer::World,      PhysicsLayer::Player,
        PhysicsLayer::Enemy,   PhysicsLayer::Projectile, PhysicsLayer::Trigger,
        PhysicsLayer::CameraBlock, PhysicsLayer::None};
    int lIdx = 0;
    for (int i = 0; i < 8; ++i) {
        if (layer == kLayerVals[i]) {
            lIdx = i;
            break;
        }
    }
    if (ui.dropdown(std::string(pfx) + "_lyr", "Layer", lIdx, kLayerNames)) {
        layer = kLayerVals[std::size_t(lIdx)];
        changed = true;
    }

    static constexpr std::array<std::string_view, 5> kMaskPresets{
        "All", "World+Default", "Characters", "None", "Custom"};
    int mIdx = 4;
    const std::uint32_t charMask = PhysicsLayer::Player | PhysicsLayer::Enemy;
    if (mask == PhysicsLayer::All)
        mIdx = 0;
    else if (mask == (PhysicsLayer::World | PhysicsLayer::Default))
        mIdx = 1;
    else if (mask == charMask)
        mIdx = 2;
    else if (mask == PhysicsLayer::None)
        mIdx = 3;

    if (ui.dropdown(std::string(pfx) + "_msk", "Mask", mIdx, kMaskPresets)) {
        if (mIdx == 0)
            mask = PhysicsLayer::All;
        else if (mIdx == 1)
            mask = PhysicsLayer::World | PhysicsLayer::Default;
        else if (mIdx == 2)
            mask = charMask;
        else if (mIdx == 3)
            mask = PhysicsLayer::None;
        if (mIdx != 4)
            changed = true;
    }
    return changed;
}

} // namespace sos::editor::panel_detail
