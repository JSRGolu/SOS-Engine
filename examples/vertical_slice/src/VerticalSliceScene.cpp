#include "VerticalSliceScene.hpp"
#include "Behaviors.hpp"
#include "ai/NavAgentComponent.hpp"
#include "ai/NavMesh.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "render/MaterialAsset.hpp"
#include "scene/AudioSourceComponent.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/ColliderComponent.hpp"
#include "scene/Components.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/ParticleEmitterComponent.hpp"
#include "scene/PointLightComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/SceneSerializer.hpp"
#include "scene/ScriptBehavior.hpp"
#include "scene/TimeOfDay.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>

namespace vertical_slice {
namespace {

namespace fs = std::filesystem;

float pseudoRand01(std::uint32_t &state) {
    state ^= state << 13u;
    state ^= state >> 17u;
    state ^= state << 5u;
    return float(state & 0x00FFFFFFu) / float(0x01000000u);
}

std::string joinAsset(const std::string &root, std::string_view rel) {
    if (root.empty())
        return std::string(rel);
    return sos::AssetPaths::pathToUtf8(sos::AssetPaths::utf8ToPath(root) /
                                       sos::AssetPaths::utf8ToPath(rel));
}

} // namespace

std::string resolveVerticalSliceAssetsDir(std::string_view executablePath) {
    std::error_code ec;
    auto hasMainScene = [&](const fs::path &dir) {
        return fs::is_regular_file(dir / "Scenes" / "Main.sos.json", ec) &&
               fs::is_regular_file(dir / "ui" / "hud.ui.json", ec);
    };

    if (!executablePath.empty()) {
        fs::path exeRoot =
            sos::AssetPaths::resourceRoot(sos::AssetPaths::utf8ToPath(executablePath));
        if (hasMainScene(exeRoot / "assets"))
            return sos::AssetPaths::pathToUtf8(exeRoot / "assets");
        if (hasMainScene(exeRoot))
            return sos::AssetPaths::pathToUtf8(exeRoot);
    }

    fs::path resRoot = sos::AssetPaths::resourceRoot();
    if (hasMainScene(resRoot / "assets"))
        return sos::AssetPaths::pathToUtf8(resRoot / "assets");

    fs::path cwd = fs::current_path(ec);
    if (hasMainScene(cwd / "assets"))
        return sos::AssetPaths::pathToUtf8(cwd / "assets");
    if (hasMainScene(cwd / "examples" / "vertical_slice" / "assets"))
        return sos::AssetPaths::pathToUtf8(cwd / "examples" / "vertical_slice" / "assets");

#ifdef SOS_VERTICAL_SLICE_ASSETS_DIR
    fs::path compiled = sos::AssetPaths::utf8ToPath(SOS_VERTICAL_SLICE_ASSETS_DIR);
    if (fs::exists(compiled, ec))
        return sos::AssetPaths::pathToUtf8(compiled);
#endif

    return "assets";
}

void populateOutpostTerrain(sos::TerrainAsset &ta) {
    ta.reset(128, 128, 1.0f);
    ta.layers[0] = {"Meadow Grass", sos::ProceduralTexture::Grass, {}, {}, 0.22f, 0.90f, 0.f, 1.0f, {0.84f, 0.96f, 0.78f}};
    ta.layers[1] = {"Outpost Trail", sos::ProceduralTexture::DirtRoad, {}, {}, 0.24f, 0.92f, 0.f, 1.0f, {0.96f, 0.90f, 0.80f}};
    ta.layers[2] = {"Highland Rock", sos::ProceduralTexture::CliffRock, {}, {}, 0.16f, 0.84f, 0.f, 1.15f, {0.88f, 0.90f, 0.94f}};
    ta.layers[3] = {"Plaza Stone", sos::ProceduralTexture::Stone, {}, {}, 0.26f, 0.78f, 0.06f, 1.0f, {0.90f, 0.92f, 0.96f}};

    for (int z = 0; z < ta.height; ++z) {
        for (int x = 0; x < ta.width; ++x) {
            const sos::Vec3 lp = ta.gridToLocal(x, z);
            const float wx = lp.x;
            const float wz = lp.z;
            const float r = std::hypot(wx, wz);

            // Central plateau (r <= 14m at y=2.0), smooth ramp down to valley (r 14..22),
            // gentle valley floor (r 22..32), perimeter rolling hills (r > 32).
            float plateauFactor = 1.0f - sos::smooth(13.5f, 21.5f, r);
            float valleyBase = 0.25f + 0.18f * std::sin(wx * 0.14f) * std::cos(wz * 0.14f);
            float hillFactor = sos::smooth(29.0f, 56.0f, r);
            float hillNoise = 6.2f + 2.4f * std::sin(wx * 0.09f + 0.6f) * std::cos(wz * 0.08f) +
                              1.4f * std::cos((wx + wz) * 0.11f);
            float h = valleyBase * (1.0f - plateauFactor) + 2.0f * plateauFactor +
                      hillFactor * std::max(0.f, hillNoise);

            ta.setHeightAt(x, z, h);

            // Paint 4-layer splat weights summing to 255
            float wStone = sos::smooth(15.5f, 10.5f, r); // Central plaza stone
            float trailDist = std::min(std::abs(wx), std::abs(wz));
            float wDirt = (1.0f - wStone) * sos::smooth(3.8f, 1.2f, trailDist) *
                          (1.0f - sos::smooth(28.0f, 38.0f, r));
            float wRock = sos::smooth(3.2f, 7.2f, h);
            float wGrass = std::max(0.05f, 1.0f - std::min(1.0f, wStone + wDirt + wRock));

            float sum = wGrass + wDirt + wRock + wStone;
            auto q = [&](float w) -> std::uint8_t {
                return static_cast<std::uint8_t>(std::clamp(std::lround((w / sum) * 255.0f), 0l, 255l));
            };
            std::uint8_t b0 = q(wGrass);
            std::uint8_t b1 = q(wDirt);
            std::uint8_t b2 = q(wRock);
            std::uint8_t b3 = static_cast<std::uint8_t>(255 - std::min(255, int(b0) + int(b1) + int(b2)));
            ta.setSplatAt(x, z, {b0, b1, b2, b3});
        }
    }
    ta.markDirtyRect(0, 0, ta.width - 1, ta.height - 1, true);
    ta.rebuildPatchTable();
}

bool buildVerticalSliceAuthoringScene(sos::Scene &scene, const std::string &rawAssetRoot,
                                      bool saveGeneratedAssets) {
    registerVerticalSliceBehaviors();
    scene.clear();

    std::string assetRoot = rawAssetRoot;
    if (!assetRoot.empty()) {
        std::error_code ec;
        auto canon = fs::weakly_canonical(sos::AssetPaths::utf8ToPath(assetRoot), ec);
        if (!ec)
            assetRoot = sos::AssetPaths::pathToUtf8(canon);
    }
    scene.audio.setAssetRoot(assetRoot);

    // Golden-hour atmosphere & AgX post settings
    sos::TimeOfDay::apply(scene.lighting, 16.5, 220.0, false);
    scene.lighting.shadows = true;
    scene.lighting.shadowRange = 64.f;
    scene.lighting.post.toneMap = sos::ToneMap::AgX;
    scene.lighting.post.bloom = true;
    scene.lighting.post.bloomIntensity = 0.24f;
    scene.lighting.post.ambientOcclusion = true;

    // 1. Sculpted Terrain
    auto terrainAsset = std::make_shared<sos::TerrainAsset>();
    populateOutpostTerrain(*terrainAsset);
    terrainAsset->sourcePath = "terrain/outpost.sosterrain";

    if (saveGeneratedAssets) {
        const fs::path terrFull = sos::AssetPaths::utf8ToPath(joinAsset(assetRoot, "terrain/outpost.sosterrain"));
        std::error_code ec;
        fs::create_directories(terrFull.parent_path(), ec);
        if (!terrainAsset->saveBinary(sos::AssetPaths::pathToUtf8(terrFull)))
            return false;
    }

    {
        sos::Entity tEnt = scene.spawn("OutpostTerrain", {0.f, 0.f, 0.f});
        sos::TerrainComponent tc;
        tc.asset = terrainAsset;
        tc.terrainPath = "terrain/outpost.sosterrain";
        tc.visible = true;
        tc.layer = sos::PhysicsLayer::World;
        tc.mask = sos::PhysicsLayer::All;
        tEnt.emplace<sos::TerrainComponent>(std::move(tc));
    }

    // 2. Instanced Foliage (>= 48 trees + rocks scattered using TerrainAsset::sampleHeight)
    {
        auto trunkMat = std::make_shared<sos::MaterialAsset>();
        trunkMat->baseColor = {0.36f, 0.24f, 0.14f};
        trunkMat->roughness = 0.90f;

        auto canopyMat = std::make_shared<sos::MaterialAsset>();
        canopyMat->baseColor = {0.18f, 0.56f, 0.24f};
        canopyMat->roughness = 0.78f;

        auto rockMat = std::make_shared<sos::MaterialAsset>();
        rockMat->baseColor = {0.48f, 0.50f, 0.54f};
        rockMat->roughness = 0.85f;
        rockMat->texture = sos::ProceduralTexture::CliffRock;

        sos::InstancedMeshComponent trunks;
        trunks.asset = sos::PrimitiveFactory::createCylinder();
        trunks.material = trunkMat;
        trunks.castsShadow = true;

        sos::InstancedMeshComponent canopies;
        canopies.asset = sos::PrimitiveFactory::createSphere();
        canopies.material = canopyMat;
        canopies.castsShadow = true;

        sos::InstancedMeshComponent rocks;
        rocks.asset = sos::PrimitiveFactory::createCube();
        rocks.material = rockMat;
        rocks.castsShadow = true;

        std::uint32_t rng = 0x505E2026u;
        int placedTrees = 0;
        while (placedTrees < 64) {
            const float angle = pseudoRand01(rng) * float(2.0 * sos::pi);
            const float dist = 21.5f + pseudoRand01(rng) * 34.0f;
            const float x = std::cos(angle) * dist;
            const float z = std::sin(angle) * dist;
            // Keep cardinal trails clear
            if (std::min(std::abs(x), std::abs(z)) < 3.5f)
                continue;
            const float y = float(terrainAsset->sampleHeight(x, z));
            const float s = 0.8f + pseudoRand01(rng) * 0.75f;
            const float trunkH = 2.2f * s;
            const float yaw = pseudoRand01(rng) * float(2.0 * sos::pi);

            trunks.add({x, y + trunkH * 0.5f, z}, {0.32f * s, trunkH, 0.32f * s}, {0.f, yaw, 0.f},
                       {0.92f, 0.86f, 0.78f});
            const float greenShade = 0.80f + pseudoRand01(rng) * 0.35f;
            canopies.add({x, y + trunkH + 0.65f * s, z}, {1.65f * s, 1.45f * s, 1.65f * s},
                         {0.f, yaw, 0.f}, {0.72f * greenShade, greenShade, 0.65f * greenShade});
            ++placedTrees;
        }

        for (int rIdx = 0; rIdx < 24; ++rIdx) {
            const float angle = pseudoRand01(rng) * float(2.0 * sos::pi);
            const float dist = 17.5f + pseudoRand01(rng) * 36.0f;
            const float x = std::cos(angle) * dist;
            const float z = std::sin(angle) * dist;
            const float y = float(terrainAsset->sampleHeight(x, z));
            const float sx = 0.7f + pseudoRand01(rng) * 1.1f;
            const float sy = 0.45f + pseudoRand01(rng) * 0.65f;
            const float sz = 0.7f + pseudoRand01(rng) * 1.1f;
            rocks.add({x, y + sy * 0.35f, z}, {sx, sy, sz},
                      {pseudoRand01(rng) * 0.4f, pseudoRand01(rng) * 6.28f, pseudoRand01(rng) * 0.4f},
                      {0.85f, 0.86f, 0.90f});
        }

        sos::Entity trunkEnt = scene.spawn("FoliageTrunks");
        trunkEnt.emplace<sos::InstancedMeshComponent>(std::move(trunks));

        sos::Entity canopyEnt = scene.spawn("FoliageCanopies");
        canopyEnt.emplace<sos::InstancedMeshComponent>(std::move(canopies));

        sos::Entity rockEnt = scene.spawn("FoliageRocks");
        rockEnt.emplace<sos::InstancedMeshComponent>(std::move(rocks));
    }

    // 3. Static GLB Environment Assets (ruins_arch.glb + Jolt Shape::Mesh)
    auto spawnRuinsArch = [&](const char *name, float x, float z, float yawRad) {
        const float y = float(terrainAsset->sampleHeight(x, z));
        sos::Entity e = scene.spawn(name, {x, y, z});
        e.transform().rotation = {0.f, yawRad, 0.f};
        e.transform().orientation = sos::quatFromAxisAngle({0.f, 1.f, 0.f}, yawRad);

        sos::GltfModelComponent gm;
        gm.path = joinAsset(assetRoot, "models/ruins_arch.glb");
        e.emplace<sos::GltfModelComponent>(std::move(gm));

        sos::ColliderComponent col;
        col.shape = sos::Shape::Mesh;
        col.layer = sos::PhysicsLayer::World;
        col.mask = sos::PhysicsLayer::All;
        e.emplace<sos::ColliderComponent>(col);
    };
    spawnRuinsArch("RuinsArch_North", 0.0f, -10.5f, 0.0f);
    spawnRuinsArch("RuinsArch_East", 11.5f, 0.0f, float(sos::pi * 0.5));

    // 4. Dynamic Jolt Physics Supply Crates (supply_crate.glb + Shape::ConvexHull + ContactInfo)
    auto spawnCrate = [&](const char *name, float x, float z, float dropOffset) {
        const float y = float(terrainAsset->sampleHeight(x, z)) + 0.55f + dropOffset;
        sos::Entity e = scene.spawn(name, {x, y, z});
        sos::GltfModelComponent gm;
        gm.path = joinAsset(assetRoot, "models/supply_crate.glb");
        e.emplace<sos::GltfModelComponent>(std::move(gm));

        sos::ColliderComponent col;
        col.shape = sos::Shape::ConvexHull;
        col.half = {0.5f, 0.5f, 0.5f};
        col.layer = sos::PhysicsLayer::Default;
        col.mask = sos::PhysicsLayer::All;
        e.emplace<sos::ColliderComponent>(col);

        sos::RigidBodyComponent rb;
        rb.motion = sos::MotionType::Dynamic;
        rb.mass = 18.0f;
        rb.restitution = 0.15;
        rb.friction = 0.65;
        e.emplace<sos::RigidBodyComponent>(rb);

        e.emplace<sos::ParticleEmitterComponent>(sos::ParticleEmitterComponent::sparks(48));
        e.get<sos::ParticleEmitterComponent>().playing = false;
        e.get<sos::ParticleEmitterComponent>().rate = 0.f;

        sos::ScriptComponent sc;
        sc.behaviorId = "CrateImpact";
        sc.properties["impactThreshold"] = "1.5";
        e.emplace<sos::ScriptComponent>(std::move(sc));
    };
    spawnCrate("SupplyCrate_1", -3.8f, 3.8f, 0.4f);
    spawnCrate("SupplyCrate_2", -3.6f, 3.9f, 1.8f);
    spawnCrate("SupplyCrate_3", 4.5f, 4.5f, 0.6f);

    // 5. Rigged & Animated Hero Player (hero_rigged.glb + CharacterController + HeroController)
    {
        const float hy = float(terrainAsset->sampleHeight(0.0f, 6.0f)) + 0.05f;
        sos::Entity hero = scene.spawn("Hero", {0.0f, hy, 6.0f});
        hero.transform().rotation = {0.f, float(sos::pi), 0.f}; // Face -Z toward plaza & beacons
        hero.transform().orientation = sos::quatFromAxisAngle({0.f, 1.f, 0.f}, float(sos::pi));

        sos::GltfModelComponent gm;
        gm.path = joinAsset(assetRoot, "models/hero_rigged.glb");
        gm.activeClip = 0;
        gm.playing = true;
        gm.loop = true;
        gm.blendDuration = 0.2f;
        hero.emplace<sos::GltfModelComponent>(std::move(gm));

        sos::CharacterControllerComponent cc;
        cc.radius = 0.4f;
        cc.height = 1.8f;
        cc.walkSpeed = 6.5f;
        cc.jumpSpeed = 8.0f;
        cc.layer = sos::PhysicsLayer::Player;
        cc.mask = sos::PhysicsLayer::All;
        hero.emplace<sos::CharacterControllerComponent>(cc);

        sos::ScriptComponent sc;
        sc.behaviorId = "HeroController";
        sc.properties["walkSpeed"] = "6.5";
        sc.properties["sprintSpeed"] = "9.5";
        sc.properties["jumpSpeed"] = "8.0";
        sc.properties["interactRange"] = "8.5";
        hero.emplace<sos::ScriptComponent>(std::move(sc));

        scene.cameraTarget = hero.uuid();
        scene.rig.mode = sos::CameraMode::ThirdPerson;
        scene.rig.orbitEnabled = true;
        scene.rig.orbitYaw = 0.0;
        scene.rig.orbitPitch = 0.35;
        scene.rig.orbitDistance = 7.5;
        scene.rig.avoidCollisions = true;
        scene.rig.orbitTargetOffset = {0.f, 1.35f, 0.f};
    }

    // 6. JumpPad Trigger Entity
    {
        const float jx = -5.5f;
        const float jz = 0.0f;
        const float jy = float(terrainAsset->sampleHeight(jx, jz));
        sos::Entity pad = scene.spawn("JumpPad_01", {jx, jy + 0.12f, jz});
        pad.transform().scale = {2.4f, 0.24f, 2.4f};

        sos::MeshComponent mc;
        mc.asset = sos::PrimitiveFactory::createCylinder();
        mc.sourceTag = "cylinder";
        auto mat = std::make_shared<sos::MaterialAsset>();
        mat->baseColor = {0.14f, 0.88f, 0.98f};
        mat->emissiveColor = {0.16f, 0.92f, 1.0f};
        mat->emission = 2.4f;
        mat->metallic = 0.55f;
        mat->roughness = 0.25f;
        mc.material = mat;
        pad.emplace<sos::MeshComponent>(std::move(mc));

        sos::ColliderComponent col;
        col.shape = sos::Shape::Box;
        col.half = {0.55f, 2.5f, 0.55f}; // Scaled by (2.4, 0.24, 2.4) -> half ~ (1.32, 0.60, 1.32)
        col.offset = {0.f, 1.5f, 0.f};
        col.isTrigger = true;
        col.layer = sos::PhysicsLayer::Trigger;
        col.mask = sos::PhysicsLayer::All;
        pad.emplace<sos::ColliderComponent>(col);

        pad.emplace<sos::PointLightComponent>(sos::Vec3{0.18f, 0.92f, 1.0f}, 5.5f, 9.0f);

        auto pt = sos::ParticleEmitterComponent::magicAura({0.20f, 0.92f, 1.0f});
        pt.rate = 14.f;
        pt.maxParticles = 128;
        pad.emplace<sos::ParticleEmitterComponent>(std::move(pt));

        sos::AudioSourceComponent as;
        as.clipPath = joinAsset(assetRoot, "audio/jump_pad.ogg");
        as.spatial = true;
        as.playOnStart = false;
        as.minDistance = 3.0f;
        as.maxDistance = 40.0f;
        pad.emplace<sos::AudioSourceComponent>(std::move(as));

        sos::ScriptComponent sc;
        sc.behaviorId = "JumpPad";
        sc.properties["launchSpeed"] = "16.0";
        sc.properties["cooldown"] = "0.35";
        sc.properties["audioClip"] = "audio/jump_pad.ogg";
        pad.emplace<sos::ScriptComponent>(std::move(sc));
    }

    // 7. Three Raycast-Interactive Energy Beacons
    auto spawnBeacon = [&](const char *name, int index, float x, float z) {
        const float y = float(terrainAsset->sampleHeight(x, z));
        sos::Entity b = scene.spawn(name, {x, y + 1.15f, z});
        b.transform().scale = {0.85f, 2.3f, 0.85f};

        sos::MeshComponent mc;
        mc.asset = sos::PrimitiveFactory::createCylinder();
        mc.sourceTag = "cylinder";
        mc.tint = {0.95f, 0.55f, 0.22f};
        mc.emission = 0.4f;
        auto mat = std::make_shared<sos::MaterialAsset>();
        mat->baseColor = {0.86f, 0.78f, 0.55f};
        mat->metallic = 0.45f;
        mat->roughness = 0.30f;
        mc.material = mat;
        b.emplace<sos::MeshComponent>(std::move(mc));

        sos::ColliderComponent col;
        col.shape = sos::Shape::Box;
        col.half = {0.65f, 0.65f, 0.65f};
        col.layer = sos::PhysicsLayer::Default;
        col.mask = sos::PhysicsLayer::All;
        b.emplace<sos::ColliderComponent>(col);

        b.emplace<sos::PointLightComponent>(sos::Vec3{1.0f, 0.62f, 0.18f}, 0.5f, 12.0f);

        auto pt = sos::ParticleEmitterComponent::sparks(96);
        pt.playing = true;
        pt.rate = 0.f; // Burst-only on activation
        pt.colorStart = {0.25f, 0.96f, 0.72f};
        pt.colorEnd = {0.10f, 0.60f, 1.0f};
        b.emplace<sos::ParticleEmitterComponent>(std::move(pt));

        sos::AudioSourceComponent as;
        as.clipPath = joinAsset(assetRoot, "audio/beacon_chime.ogg");
        as.spatial = true;
        as.playOnStart = false;
        as.minDistance = 3.0f;
        as.maxDistance = 46.0f;
        b.emplace<sos::AudioSourceComponent>(std::move(as));

        sos::ScriptComponent sc;
        sc.behaviorId = "InteractBeacon";
        sc.properties["beaconIndex"] = std::to_string(index);
        sc.properties["activeIntensity"] = "9.0";
        sc.properties["idleIntensity"] = "0.5";
        sc.properties["audioClip"] = "audio/beacon_chime.ogg";
        b.emplace<sos::ScriptComponent>(std::move(sc));
    };
    spawnBeacon("Beacon_North", 1, 0.0f, -7.0f);
    spawnBeacon("Beacon_East", 2, 8.8f, 0.0f);
    spawnBeacon("Beacon_South", 3, 0.0f, 12.5f);

    // 8. AI Sentinel (SentinelAi + NavAgent) and Scout Drone (built-in PatrolAgent + NavAgent)
    {
        const float sx = 7.5f;
        const float sz = -7.5f;
        const float sy = float(terrainAsset->sampleHeight(sx, sz));
        sos::Entity sentinel = scene.spawn("Sentinel_01", {sx, sy + 0.9f, sz});
        sentinel.transform().scale = {0.9f, 1.7f, 0.9f};

        sos::MeshComponent mc;
        mc.asset = sos::PrimitiveFactory::createCylinder();
        mc.sourceTag = "cylinder";
        mc.tint = {0.88f, 0.55f, 0.20f};
        mc.emission = 1.2f;
        auto mat = std::make_shared<sos::MaterialAsset>();
        mat->baseColor = {0.35f, 0.38f, 0.44f};
        mat->metallic = 0.75f;
        mat->roughness = 0.28f;
        mc.material = mat;
        sentinel.emplace<sos::MeshComponent>(std::move(mc));

        sos::NavAgentComponent na;
        na.radius = 0.5f;
        na.height = 1.8f;
        na.maxSpeed = 3.2f;
        na.stoppingDistance = 0.5f;
        sentinel.emplace<sos::NavAgentComponent>(na);

        sentinel.emplace<sos::PointLightComponent>(sos::Vec3{1.0f, 0.68f, 0.20f}, 4.5f, 10.0f);
        auto pt = sos::ParticleEmitterComponent::sparks(48);
        pt.rate = 0.f;
        pt.colorStart = {1.0f, 0.22f, 0.22f};
        sentinel.emplace<sos::ParticleEmitterComponent>(std::move(pt));

        sos::ScriptComponent sc;
        sc.behaviorId = "SentinelAi";
        sc.properties["patrolA"] = "7.5, 2.0, -7.5";
        sc.properties["patrolB"] = "-7.5, 2.0, -7.5";
        sc.properties["patrolC"] = "7.5, 2.0, 4.0";
        sc.properties["sightRange"] = "14.0";
        sentinel.emplace<sos::ScriptComponent>(std::move(sc));
    }

    {
        const float dx = -8.0f;
        const float dz = -7.0f;
        const float dy = float(terrainAsset->sampleHeight(dx, dz));
        sos::Entity drone = scene.spawn("PatrolDrone_01", {dx, dy + 0.6f, dz});
        drone.transform().scale = {0.75f, 0.75f, 0.75f};

        sos::MeshComponent mc;
        mc.asset = sos::PrimitiveFactory::createSphere();
        mc.sourceTag = "sphere";
        mc.tint = {0.35f, 0.85f, 1.0f};
        mc.emission = 1.5f;
        auto mat = std::make_shared<sos::MaterialAsset>();
        mat->baseColor = {0.25f, 0.68f, 0.92f};
        mat->metallic = 0.60f;
        mat->roughness = 0.25f;
        mc.material = mat;
        drone.emplace<sos::MeshComponent>(std::move(mc));

        sos::NavAgentComponent na;
        na.radius = 0.45f;
        na.height = 1.4f;
        na.maxSpeed = 3.0f;
        na.stoppingDistance = 0.5f;
        drone.emplace<sos::NavAgentComponent>(na);

        sos::ScriptComponent sc;
        sc.behaviorId = "PatrolAgent";
        sc.properties["waypoint"] = "-8.0, 2.0, 7.0";
        drone.emplace<sos::ScriptComponent>(std::move(sc));
    }

    // 9. Spatial Ambient OGG Audio Source
    {
        sos::Entity wind = scene.spawn("AmbientWind", {0.f, 4.f, 0.f});
        sos::AudioSourceComponent as;
        as.clipPath = joinAsset(assetRoot, "audio/ambient_wind.ogg");
        as.bus = sos::AudioBus::Ambience;
        as.volume = 0.45f;
        as.loop = true;
        as.playOnStart = true;
        as.spatial = true;
        as.minDistance = 8.0f;
        as.maxDistance = 85.0f;
        wind.emplace<sos::AudioSourceComponent>(std::move(as));
    }

    // 10. Bake & optionally persist NavMesh + Scene JSON
    scene.navMesh = sos::NavMesh::bakeFromScene(scene);
    if (!scene.navMesh || !scene.navMesh->valid())
        return false;

    if (saveGeneratedAssets) {
        const fs::path navFull = sos::AssetPaths::utf8ToPath(joinAsset(assetRoot, "nav/outpost.sosnav"));
        std::error_code ec;
        fs::create_directories(navFull.parent_path(), ec);
        if (!scene.navMesh->saveBinary(sos::AssetPaths::pathToUtf8(navFull)))
            return false;

        const fs::path sceneFull =
            sos::AssetPaths::utf8ToPath(joinAsset(assetRoot, "Scenes/Main.sos.json"));
        fs::create_directories(sceneFull.parent_path(), ec);
        if (!sos::SceneSerializer::saveFile(sos::AssetPaths::pathToUtf8(sceneFull), scene, assetRoot))
            return false;
    }

    return true;
}

VerticalSliceScene::VerticalSliceScene(std::string assetRoot)
    : assetRoot_(assetRoot.empty() ? resolveVerticalSliceAssetsDir() : std::move(assetRoot)) {}

VerticalSliceScene::~VerticalSliceScene() { VerticalSliceStateStore::erase(this); }

void VerticalSliceScene::build() {
    registerVerticalSliceBehaviors();
    loaded_ = false;
    lastError_.clear();
    hudDoc_.reset();
    hudBindings_.clear();
    VerticalSliceStateStore::reset(this);

    if (assetRoot_.empty())
        assetRoot_ = resolveVerticalSliceAssetsDir();
    audio.setAssetRoot(assetRoot_);

    const std::string sceneFile = joinAsset(assetRoot_, "Scenes/Main.sos.json");
    sos::SceneSerializeOptions opt;
    opt.assetRoot = assetRoot_;
    opt.assets = &assetCache_;
    opt.preserveIds = true;

    auto res = sos::SceneSerializer::loadFile(sceneFile, *this, true, opt);
    if (!res.ok) {
        lastError_ = res.error;
        SOS_LOG_ERROR("VerticalSliceScene: failed to load " + sceneFile + ": " + res.error);
        return;
    }
    audio.setAssetRoot(assetRoot_);

    // Load pre-baked binary NavMesh (or bake fallback if missing)
    const fs::path navFile = sos::AssetPaths::utf8ToPath(joinAsset(assetRoot_, "nav/outpost.sosnav"));
    navMesh = sos::NavMesh::loadBinary(navFile);
    if (!navMesh || !navMesh->valid())
        navMesh = sos::NavMesh::bakeFromScene(*this);

    // Load declarative HUD
    const fs::path uiFile = sos::AssetPaths::utf8ToPath(joinAsset(assetRoot_, "ui/hud.ui.json"));
    auto uiRes = sos::UiDocument::loadFile(uiFile, &assetCache_);
    if (uiRes) {
        hudDoc_ = std::move(uiRes.document);
        hudBindings_.bindText("playerClipBadge", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            return "CLIP: " + st.activeClip + (st.playerGrounded ? "  |  GROUNDED" : "  |  AIRBORNE");
        });
        hudBindings_.bindText("beaconsText", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            return std::to_string(st.beaconsActivated) + " / " + std::to_string(st.totalBeacons);
        });
        hudBindings_.bindFloat("beaconProgress", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            return st.totalBeacons > 0
                       ? float(st.beaconsActivated) / float(st.totalBeacons)
                       : 0.f;
        });
        hudBindings_.bindText("beaconPct", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            int pct = st.totalBeacons > 0 ? (st.beaconsActivated * 100) / st.totalBeacons : 0;
            return std::to_string(pct) + "%";
        });
        hudBindings_.bindText("scoreText", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            return std::to_string(st.score);
        });
        hudBindings_.bindText("sentinelText", [this]() {
            const auto &st = VerticalSliceStateStore::get(this);
            return std::string(st.sentinelAlerted ? "ALERT!" : "Patrolling");
        });
        hudBindings_.bindVisible("showInteractHint", [this]() {
            return VerticalSliceStateStore::get(this).showInteractHint;
        });
        hudBindings_.bindText("interactHintText", [this]() {
            return VerticalSliceStateStore::get(this).interactHint;
        });
    } else {
        SOS_LOG_WARN("VerticalSliceScene: failed to load HUD: " + uiRes.error);
    }

    loaded_ = true;
}

void VerticalSliceScene::drawUi(sos::UiContext &ui) {
    if (hudDoc_)
        hudDoc_->draw(ui, hudBindings_);
}

} // namespace vertical_slice
