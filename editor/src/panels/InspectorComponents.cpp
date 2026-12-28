#include "PanelCommon.hpp"
#include "assets/AssetPaths.hpp"
#include "editor/AssetActions.hpp"
#include "scene/BehaviorRegistry.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

namespace sos::editor {

void EditorPanels::drawEntityPhysicsAndAiInspector(UiContext &ui, Scene &scene, Entity e,
                                                   EditorState &state, UndoStack &undo,
                                                   const ProjectWorkspace *ws,
                                                   AssetCache *assets) {
    (void)scene;
    const bool recordUndo = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    const std::string_view assetRoot = ws ? std::string_view(ws->rootDir()) : std::string_view{};

    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != e.id())) {
            editingEntity_ = true;
            editEntityId_ = e.id();
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(e, assetRoot);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == e.id()) {
            std::string after = SceneSerializer::serializeEntity(e, assetRoot);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), e.id(), std::move(editBeforeEntityJson_), std::move(after),
                    opt));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(e, assetRoot);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), e.id(), before, std::move(after), opt));
        }
    };
    auto checkboxWithUndo = [&](std::string_view lbl, bool &field, std::string undoLbl) {
        bool val = field;
        if (ui.checkbox(lbl, val)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            field = val;
            commitDiscrete(std::move(undoLbl), before);
        }
    };

    // --- Point / Spot Light ---
    if (auto *plPtr = e.tryGet<PointLightComponent>();
        plPtr && ui.collapsingHeader("ch_light", "Point / Spot Light", openLight_)) {
        auto &pl = *plPtr;
        bool isSpot = pl.isSpot();
        if (ui.toggle("Spotlight Mode", isSpot)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            if (isSpot)
                pl = PointLightComponent::spot(pl.color, pl.intensity, pl.range, {0, -1, 0});
            else {
                pl.innerConeCos = -2.f;
                pl.outerConeCos = -2.f;
            }
            commitDiscrete("Toggle Spotlight", before);
        }
        ui.colorPicker("pl_col", "Color", pl.color);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Color");

        ui.dragFloat("pl_int", "Intensity", pl.intensity, 0.1f, 0.f, 100.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Intensity");

        ui.dragFloat("pl_rng", "Range", pl.range, 0.2f, 0.5f, 200.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Light Range");

        checkboxWithUndo("Casts Shadow", pl.castsShadow, "Toggle Light Shadow");

        if (pl.isSpot()) {
            ui.vec3Field("pl_dir", "Direction", pl.direction, 0.05f, 0.f);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) {
                pl.direction = unit(pl.direction, {0, -1, 0});
                finishContinuous("Edit Spot Direction");
            }
            float innerDeg =
                float(std::acos(std::clamp(double(pl.innerConeCos), -1.0, 1.0)) * 180.0 / pi);
            float outerDeg =
                float(std::acos(std::clamp(double(pl.outerConeCos), -1.0, 1.0)) * 180.0 / pi);
            if (ui.slider("Inner Deg", innerDeg, 2.f, 80.f, "%.1f"))
                pl.innerConeCos = float(std::cos(double(innerDeg) * pi / 180.0));
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Spot Inner");
            if (ui.slider("Outer Deg", outerDeg, innerDeg + 1.f, 88.f, "%.1f"))
                pl.outerConeCos = float(std::cos(double(outerDeg) * pi / 180.0));
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Spot Outer");
        }
        if (ui.button("Remove Light")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<PointLightComponent>();
            commitDiscrete("Remove Light", before);
        }
    }

    // --- Collider ---
    if (auto *colPtr = e.tryGet<ColliderComponent>();
        colPtr && ui.collapsingHeader("ch_col", "Collider", openCollider_)) {
        auto &col = *colPtr;
        static constexpr std::array<std::string_view, 5> kShapes{
            "Box", "Sphere", "Capsule", "ConvexHull", "Mesh"};
        int sIdx = std::clamp(int(col.shape), 0, 4);
        if (ui.dropdown("col_shp", "Shape", sIdx, kShapes)) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            col.shape = Shape(sIdx);
            commitDiscrete("Change Collider Shape", before);
        }
        if (col.shape == Shape::Box) {
            ui.vec3Field("col_h", "Half Extents", col.half, 0.05f, 0.5f);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Collider Half");
        } else if (col.shape == Shape::Sphere || col.shape == Shape::Capsule) {
            float rad = float(col.radius);
            if (ui.dragFloat("col_r", "Radius", rad, 0.02f, 0.02f, 100.f, "%.2f"))
                col.radius = double(rad);
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Collider Radius");
            if (col.shape == Shape::Capsule) {
                float seg = float(col.segment);
                if (ui.dragFloat("col_s", "Half Segment", seg, 0.02f, 0.f, 100.f, "%.2f"))
                    col.segment = double(seg);
                if (ui.lastItemEditStarted()) beginContinuous();
                if (ui.lastItemEditFinished()) finishContinuous("Edit Capsule Segment");
            }
        }
        ui.vec3Field("col_off", "Center Offset", col.offset, 0.02f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Collider Offset");

        checkboxWithUndo("Is Trigger", col.isTrigger, "Toggle Trigger");

        {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            if (panel_detail::drawPhysicsLayerMask(ui, "col", col.layer, col.mask))
                commitDiscrete("Edit Collider Layer/Mask", before);
        }

        if (ui.button("Remove Collider")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ColliderComponent>();
            commitDiscrete("Remove Collider", before);
        }
    }

    // --- RigidBody ---
    if (auto *rbPtr = e.tryGet<RigidBodyComponent>();
        rbPtr && ui.collapsingHeader("ch_rb", "RigidBody", openBody_)) {
        auto &rb = *rbPtr;
        static constexpr std::array<std::string_view, 3> kMotionTypes{"Static", "Kinematic",
                                                                        "Dynamic"};
        int motionIdx = std::clamp(int(rb.motion), 0, 2);
        if (ui.dropdown("rb_motion", "Motion Type", motionIdx, kMotionTypes)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            rb.motion = MotionType(motionIdx);
            if (rb.motion == MotionType::Dynamic)
                rb.mass = std::max(0.001f, rb.mass);
            rb.inverseMass =
                (rb.motion == MotionType::Dynamic && rb.mass > 0.f) ? (1.0 / double(rb.mass)) : 0.0;
            commitDiscrete("Change Motion Type", before);
        }
        if (rb.motion == MotionType::Dynamic) {
            float mass = std::max(0.001f, rb.mass);
            if (ui.dragFloat("rb_m", "Mass", mass, 0.1f, 0.001f, 10000.f, "%.3f")) {
                rb.mass = std::max(0.001f, mass);
                rb.inverseMass =
                    (rb.motion == MotionType::Dynamic && rb.mass > 0.f)
                        ? (1.0 / double(rb.mass))
                        : 0.0;
            }
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Mass");
        }
        float grav = float(rb.gravity), fric = float(rb.friction), rest = float(rb.restitution);
        if (ui.dragFloat("rb_g", "Gravity Scale", grav, 0.05f, -5.f, 10.f, "%.2f"))
            rb.gravity = double(grav);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Gravity");

        if (ui.slider("Friction", fric, 0.f, 1.f, "%.2f"))
            rb.friction = double(fric);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Friction");

        if (ui.slider("Restitution", rest, 0.f, 1.f, "%.2f"))
            rb.restitution = double(rest);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Restitution");

        ui.slider("Linear Damping", rb.linearDamping, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Linear Damping");

        ui.slider("Angular Damping", rb.angularDamping, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Angular Damping");

        ui.beginRow(3, 26.f);
        checkboxWithUndo("Lock X", rb.lockRotationX, "Toggle Lock Rot X");
        checkboxWithUndo("Lock Y", rb.lockRotationY, "Toggle Lock Rot Y");
        checkboxWithUndo("Lock Z", rb.lockRotationZ, "Toggle Lock Rot Z");
        ui.endRow();

        char velBuf[64]{};
        std::snprintf(velBuf, sizeof(velBuf), "%.1f, %.1f, %.1f", rb.velocity.x, rb.velocity.y,
                      rb.velocity.z);
        ui.valueRow("Velocity", velBuf, ui.theme().muted);
        ui.valueRow("Grounded", rb.grounded ? "Yes" : "No",
                    rb.grounded ? ui.theme().success : ui.theme().muted);

        if (ui.button("Remove RigidBody")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<RigidBodyComponent>();
            commitDiscrete("Remove RigidBody", before);
        }
    }

    // --- CharacterController (Jolt CharacterVirtual) ---
    if (auto *ccPtr = e.tryGet<CharacterControllerComponent>();
        ccPtr && ui.collapsingHeader("ch_cc", "Character Controller", openCharCtrl_)) {
        auto &cc = *ccPtr;
        ui.dragFloat("cc_rad", "Radius", cc.radius, 0.02f, 0.05f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Character Radius");

        ui.dragFloat("cc_ht", "Height", cc.height, 0.05f, 0.2f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Character Height");

        ui.dragFloat("cc_ws", "Walk Speed", cc.walkSpeed, 0.1f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Walk Speed");

        ui.dragFloat("cc_js", "Jump Speed", cc.jumpSpeed, 0.1f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Jump Speed");

        ui.dragFloat("cc_gs", "Gravity Scale", cc.gravityScale, 0.05f, 0.f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Character Gravity");

        ui.slider("Max Slope (deg)", cc.maxSlopeAngleDeg, 5.f, 85.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Max Slope");

        ui.dragFloat("cc_step", "Step Height", cc.stepUpHeight, 0.02f, 0.f, 2.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Step Height");

        {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            if (panel_detail::drawPhysicsLayerMask(ui, "cc", cc.layer, cc.mask))
                commitDiscrete("Edit Character Layer/Mask", before);
        }

        ui.valueRow("Grounded", cc.grounded ? "Yes" : "No",
                    cc.grounded ? ui.theme().success : ui.theme().muted);

        if (ui.button("Remove Character Controller")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<CharacterControllerComponent>();
            commitDiscrete("Remove Character Controller", before);
        }
    }

    // --- NavAgent (Recast / Detour Crowd) ---
    if (auto *naPtr = e.tryGet<NavAgentComponent>();
        naPtr && ui.collapsingHeader("ch_navag", "NavAgent", openNavAgent_)) {
        auto &na = *naPtr;
        ui.dragFloat("na_rad", "Radius", na.radius, 0.02f, 0.05f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Radius");

        ui.dragFloat("na_ht", "Height", na.height, 0.05f, 0.2f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Height");

        ui.dragFloat("na_spd", "Max Speed", na.maxSpeed, 0.1f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Speed");

        ui.dragFloat("na_acc", "Max Accel", na.maxAcceleration, 0.2f, 0.f, 100.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Accel");

        ui.dragFloat("na_stop", "Stop Dist", na.stoppingDistance, 0.02f, 0.02f, 20.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Stop Dist");

        checkboxWithUndo("Auto Brake", na.autoBrake, "Toggle NavAgent Auto Brake");
        checkboxWithUndo("Has Target", na.hasTarget, "Toggle NavAgent Target");
        ui.vec3Field("na_tgt", "Target", na.target, 0.1f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit NavAgent Target");

        if (ui.button("Remove NavAgent")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<NavAgentComponent>();
            commitDiscrete("Remove NavAgent", before);
        }
    }
}

void EditorPanels::drawEntityMediaAndScriptInspector(UiContext &ui, Scene &scene, Entity e,
                                                     EditorState &state, UndoStack &undo,
                                                     EditorPanelActions &act,
                                                     const ProjectWorkspace *ws,
                                                     AssetCache *assets) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    const std::string_view assetRoot = ws ? std::string_view(ws->rootDir()) : std::string_view{};

    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != e.id())) {
            editingEntity_ = true;
            editEntityId_ = e.id();
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(e, assetRoot);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == e.id()) {
            std::string after = SceneSerializer::serializeEntity(e, assetRoot);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), e.id(), std::move(editBeforeEntityJson_), std::move(after),
                    opt));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(e, assetRoot);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), e.id(), before, std::move(after), opt));
        }
    };
    auto checkboxWithUndo = [&](std::string_view lbl, bool &field, std::string undoLbl) {
        bool val = field;
        if (ui.checkbox(lbl, val)) {
            std::string before =
                recordUndo ? SceneSerializer::serializeEntity(e, assetRoot) : std::string{};
            field = val;
            commitDiscrete(std::move(undoLbl), before);
        }
    };
    auto textInputWithUndo = [&](std::string_view idStr, std::string_view lbl, std::string &field,
                                 std::size_t maxLen, std::string_view ph, std::string undoLbl) {
        std::string prevVal = field;
        if (ui.textInput(idStr, lbl, field, maxLen, ph) && recordUndo) {
            if (!editingEntity_ || editEntityId_ != e.id()) {
                std::string curVal = std::move(field);
                field = std::move(prevVal);
                beginContinuous();
                field = std::move(curVal);
            }
        }
        if (ui.isTextInputCommitted())
            finishContinuous(std::move(undoLbl));
    };

    // --- Particle Emitter ---
    if (auto *ptPtr = e.tryGet<ParticleEmitterComponent>();
        ptPtr && ui.collapsingHeader("ch_pt", "Particle Emitter", openParticles_)) {
        auto &pt = *ptPtr;
        static constexpr std::array<std::string_view, 7> kPtPre{
            "Preset...", "Fire", "Smoke", "Sparks", "Fireflies", "Rain", "Magic Aura"};
        int pIdx = 0;
        if (ui.dropdown("pt_pre", "Preset", pIdx, kPtPre) && pIdx > 0) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            if (pIdx == 1) pt = ParticleEmitterComponent::fire();
            else if (pIdx == 2) pt = ParticleEmitterComponent::smoke();
            else if (pIdx == 3) pt = ParticleEmitterComponent::sparks();
            else if (pIdx == 4) pt = ParticleEmitterComponent::fireflies();
            else if (pIdx == 5) pt = ParticleEmitterComponent::rain();
            else if (pIdx == 6) pt = ParticleEmitterComponent::magicAura();
            commitDiscrete("Particle Preset", before);
        }
        checkboxWithUndo("Playing", pt.playing, "Toggle Particles");
        ui.beginRow(3, 26.f);
        if (ui.button("Burst"))
            pt.emitBurst(24);
        if (ui.button("Restart"))
            pt.restart();
        if (ui.button("Prewarm")) {
            WorldTransform wt = scene.worldTransform(e, false);
            pt.prewarm(1.5, wt.position);
        }
        ui.endRow();

        ui.dragFloat("pt_rate", "Rate (/s)", pt.rate, 1.f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Rate");

        ui.colorPicker("pt_cs", "Color Start", pt.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle Color");

        ui.colorPicker("pt_ce", "Color End", pt.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Particle End Color");

        if (ui.button("Tune in Effects Window")) {
            state.dock.showBottom = true;
            state.bottomTab = 1;
            state.effectsSubTab = 2;
        }
        if (ui.button("Remove Particles")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ParticleEmitterComponent>();
            commitDiscrete("Remove Particles", before);
        }
    }

    // --- Ribbon Trail ---
    if (auto *trPtr = e.tryGet<TrailComponent>();
        trPtr && ui.collapsingHeader("ch_tr_fx", "Ribbon Trail", openTrail_)) {
        auto &tr = *trPtr;
        checkboxWithUndo("Emitting", tr.emitting, "Toggle Trail");
        ui.dragFloat("tr_life", "Lifetime (s)", tr.lifetime, 0.05f, 0.05f, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Lifetime");

        ui.dragFloat("tr_ws", "Width Start", tr.widthStart, 0.02f, 0.01f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Width");

        ui.dragFloat("tr_we", "Width End", tr.widthEnd, 0.02f, 0.0f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail End Width");

        ui.colorPicker("tr_cs", "Color Start", tr.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Color");

        ui.colorPicker("tr_ce", "Color End", tr.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail End Color");

        ui.dragFloat("tr_em", "HDR Emission", tr.emission, 0.1f, 0.f, 25.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Trail Emission");

        ui.beginRow(2, 26.f);
        if (ui.button("Clear Ribbon"))
            tr.clear();
        if (ui.button("Effects Window")) {
            state.dock.showBottom = true;
            state.bottomTab = 1;
            state.effectsSubTab = 2;
        }
        ui.endRow();

        if (ui.button("Remove Trail")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<TrailComponent>();
            commitDiscrete("Remove Trail", before);
        }
    }

    // --- Terrain Component ---
    if (auto *tcPtr = e.tryGet<TerrainComponent>();
        tcPtr && tcPtr->asset && ui.collapsingHeader("ch_terr", "Terrain Heightfield", openTerrain_)) {
        auto &tc = *tcPtr;
        const auto &ta = *tc.asset;
        ui.valueRow("Grid", std::to_string(ta.width) + " x " + std::to_string(ta.height),
                    ui.theme().accent);
        ui.valueRow("World Size",
                    std::to_string(int(ta.worldWidth())) + "m x " +
                        std::to_string(int(ta.worldDepth())) + "m",
                    ui.theme().muted);
        checkboxWithUndo("Visible", tc.visible, "Toggle Terrain Visible");
        checkboxWithUndo("Casts Shadow", tc.castsShadow, "Toggle Terrain Shadow");
        if (ui.button("Open Terrain Sculptor", 0.f, true)) {
            state.dock.showBottom = true;
            state.bottomTab = 2;
        }
        if (ui.button("Remove Terrain")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<TerrainComponent>();
            commitDiscrete("Remove Terrain", before);
        }
    }

    // --- Audio Source ---
    if (auto *asPtr = e.tryGet<AudioSourceComponent>();
        asPtr && ui.collapsingHeader("ch_aud", "Audio Source", openAudio_)) {
        auto &as = *asPtr;
        UiRect clipSlot = ui.allocateRect(0.f, 24.f);
        ui.canvas().roundedRect(clipSlot.x, clipSlot.y, clipSlot.w, clipSlot.h,
                                ui.theme().controlBg, 0.9f, 3.f, 1.f, ui.theme().border, 0.3f);
        std::string cName =
            !as.clipPath.empty() ? panel_detail::shortFileName(as.clipPath) : "Drop .wav/.mp3/.ogg here";
        ui.canvas().textAligned(clipSlot.x + 6.f, clipSlot.y, clipSlot.w - 12.f, clipSlot.h,
                                "Clip: " + cName, panel_detail::uiTextScale(ui.theme(), 1.05f),
                                !as.clipPath.empty() ? ui.theme().accent : ui.theme().muted,
                                TextAlign::Start, TextAlign::Center, 0.95f, ui.theme().font);
        if (ws && assets) {
            if (auto dropped = ui.acceptDragDrop(clipSlot, "asset:audio")) {
                AssetActions::assignAudioToEntity(scene, undo, state, *ws, *assets, e.id(),
                                                  dropped->data);
            }
        }
        if (!as.clipPath.empty() && ui.button("Preview Audio Clip"))
            act.requestPreviewAudioPath = as.clipPath;

        static constexpr std::array<std::string_view, 5> kBuses{"Master", "Sfx", "Music", "Ambient",
                                                                "Ui"};
        int busIdx = int(as.bus);
        if (ui.dropdown("as_bus", "Bus", busIdx, kBuses)) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            as.bus = AudioBus(busIdx);
            commitDiscrete("Change Audio Bus", before);
        }
        ui.slider("Volume", as.volume, 0.f, 2.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Audio Volume");

        ui.slider("Pitch", as.pitch, 0.25f, 2.5f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Audio Pitch");

        checkboxWithUndo("Loop", as.loop, "Toggle Audio Loop");
        checkboxWithUndo("Play on Start", as.playOnStart, "Toggle PlayOnStart");
        checkboxWithUndo("Spatial 3D", as.spatial, "Toggle Spatial Audio");
        if (as.spatial) {
            ui.dragFloat("as_mind", "Min Distance", as.minDistance, 0.2f, 0.2f, 100.f, "%.1f");
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Audio MinDist");
            ui.dragFloat("as_maxd", "Max Distance", as.maxDistance, 0.5f, as.minDistance + 0.5f,
                         500.f, "%.1f");
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit Audio MaxDist");
        }
        if (ui.button("Remove Audio Source")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<AudioSourceComponent>();
            commitDiscrete("Remove Audio Source", before);
        }
    }

    // --- Script / Behavior ---
    if (auto *scPtr = e.tryGet<ScriptComponent>();
        scPtr && ui.collapsingHeader("ins_script", "Script / Behavior", openScript_)) {
        auto &sc = *scPtr;
        checkboxWithUndo("Enabled", sc.enabled, "Toggle Script Enabled");
        std::vector<std::string> regIds = BehaviorRegistry::global().registeredIds();
        std::vector<std::string_view> behOptions;
        behOptions.reserve(regIds.size() + 1);
        int presetIdx = int(regIds.size());
        for (std::size_t i = 0; i < regIds.size(); ++i) {
            behOptions.push_back(regIds[i]);
            if (sc.behaviorId == regIds[i])
                presetIdx = int(i);
        }
        behOptions.push_back("Custom");
        if (ui.dropdown("sc_beh", "Behavior", presetIdx, behOptions)) {
            if (presetIdx >= 0 && std::size_t(presetIdx) < regIds.size()) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.behaviorId = regIds[std::size_t(presetIdx)];
                for (const auto &[k, defV] : BehaviorRegistry::global().defaultProperties(sc.behaviorId)) {
                    if (sc.properties.find(k) == sc.properties.end())
                        sc.properties[k] = defV;
                }
                commitDiscrete("Change Script Behavior", before);
            }
        }
        textInputWithUndo("sc_id", "Behavior ID", sc.behaviorId, 64, "ScriptRules",
                          "Edit Behavior ID");

        if (ui.collapsingHeader("sc_props", "Properties (PropertyBag)", openScriptProps_)) {
            std::string deleteKey;
            std::vector<std::string> keys;
            keys.reserve(sc.properties.size());
            for (const auto &[k, v] : sc.properties) {
                (void)v;
                keys.push_back(k);
            }
            for (std::size_t propIdx = 0; propIdx < keys.size(); ++propIdx) {
                const std::string &k = keys[propIdx];
                std::string &valRef = sc.properties[k];
                ui.pushId("scp_" + k);
                ui.beginSplitRow(0.76f, 26.f, 4.f);
                textInputWithUndo("val", k, valRef, 128, "value", "Edit Script Property");
                if (ui.button("Del"))
                    deleteKey = k;
                ui.endRow();
                ui.popId();
            }
            if (!deleteKey.empty()) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.properties.erase(deleteKey);
                commitDiscrete("Delete Script Property", before);
            }

            ui.beginRow(2, 26.f);
            ui.textInput("sc_nk", {}, newScriptPropKey_, 48, "key");
            ui.textInput("sc_nv", {}, newScriptPropVal_, 128, "value");
            ui.endRow();
            if (ui.button("+ Add Property")) {
                std::string k = newScriptPropKey_;
                if (k.empty()) {
                    int n = 1;
                    do {
                        k = "param_" + std::to_string(n++);
                    } while (sc.properties.count(k));
                }
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.properties[k] = newScriptPropVal_;
                newScriptPropKey_.clear();
                newScriptPropVal_.clear();
                commitDiscrete("Add Script Property", before);
            }
        }

        if (sc.behaviorId == "ScriptRules" || !sc.rules.empty()) {
            if (ui.button("+ Add Rule")) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                ScriptRule r;
                r.trigger = ScriptTrigger::OnUpdate;
                r.action = ScriptAction::Rotate;
                r.vecParam = {0.0, 1.0, 0.0};
                sc.rules.push_back(std::move(r));
                commitDiscrete("Add Script Rule", before);
            }
            static constexpr std::array<std::string_view, 6> kTriggers{
                "OnStart", "OnUpdate", "OnTimer", "OnTrigger", "OnCollision", "OnKey"};
            static constexpr std::array<std::string_view, 11> kActions{
                "Rotate",      "Translate",     "OscillateY", "SetVelocity",
                "ToggleLight", "SetVisible",    "EmitBurst",  "PlaySound",
                "DestroySelf", "LoadScene",     "QuitGame"};

            int removeIdx = -1;
            for (std::size_t ri = 0; ri < sc.rules.size(); ++ri) {
                auto &r = sc.rules[ri];
                std::string pfx = "sr_" + std::to_string(ri);
                ui.separator();
                int trigIdx = int(r.trigger);
                if (ui.dropdown(pfx + "_t", "Trigger #" + std::to_string(ri + 1), trigIdx,
                                kTriggers)) {
                    std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                    r.trigger = ScriptTrigger(trigIdx);
                    commitDiscrete("Change Rule Trigger", before);
                }
                int actIdx = int(r.action);
                if (ui.dropdown(pfx + "_a", "Action", actIdx, kActions)) {
                    std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                    r.action = ScriptAction(actIdx);
                    commitDiscrete("Change Rule Action", before);
                }
                if (r.trigger == ScriptTrigger::OnTimer) {
                    ui.dragFloat(pfx + "_iv", "Interval (s)", r.interval, 0.1f, 0.05f, 120.f,
                                 "%.2f");
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Interval");
                } else if (r.trigger == ScriptTrigger::OnKeyPressed) {
                    textInputWithUndo(pfx + "_k", "Key / Action", r.keyName, 32, "Space",
                                      "Edit Rule Key");
                }
                if (r.action == ScriptAction::Rotate || r.action == ScriptAction::Translate ||
                    r.action == ScriptAction::OscillateY || r.action == ScriptAction::SetVelocity) {
                    ui.vec3Field(pfx + "_v", "Vec Param", r.vecParam, 0.1f);
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Vec3");
                }
                if (r.action == ScriptAction::OscillateY || r.action == ScriptAction::ToggleLight ||
                    r.action == ScriptAction::SetVisible || r.action == ScriptAction::EmitParticles) {
                    ui.dragFloat(pfx + "_f", "Value", r.floatParam, 0.1f, 0.f, 100.f, "%.2f");
                    if (ui.lastItemEditStarted()) beginContinuous();
                    if (ui.lastItemEditFinished()) finishContinuous("Edit Rule Value");
                }
                if (r.action == ScriptAction::LoadScene) {
                    textInputWithUndo(pfx + "_s", "Target Scene", r.stringParam, 64, "Main",
                                      "Edit Target Scene");
                }
                if (ui.button("Delete Rule #" + std::to_string(ri + 1)))
                    removeIdx = int(ri);
            }
            if (removeIdx >= 0 && std::size_t(removeIdx) < sc.rules.size()) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                sc.rules.erase(sc.rules.begin() + removeIdx);
                commitDiscrete("Delete Script Rule", before);
            }
        }

        ui.beginRow(2, 26.f);
        if (ws && ws->isOpen() && ui.button("+ New C++ Behavior")) {
            std::string clsName;
            for (char ch : sc.behaviorId) {
                if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')
                    clsName.push_back(ch);
            }
            if (clsName.empty() || clsName == "ScriptRules")
                clsName = "CustomBehavior";
            if (!std::isalpha(static_cast<unsigned char>(clsName[0])) && clsName[0] != '_')
                clsName.insert(clsName.begin(), '_');

            auto scriptsDir = AssetPaths::utf8ToPath(ws->rootDir()) / "Scripts";
            std::error_code ec;
            std::filesystem::create_directories(scriptsDir, ec);
            auto hdr = scriptsDir / (clsName + ".hpp");
            auto cpp = scriptsDir / (clsName + ".cpp");
            if (!std::filesystem::exists(hdr, ec)) {
                std::ofstream out(hdr, std::ios::binary);
                out << "#pragma once\n"
                    << "#include \"scene/BehaviorRegistry.hpp\"\n\n"
                    << "// Link into your custom Studio or Runtime target in CMakeLists.txt:\n"
                    << "//   add_sos_game_editor(MyGameEditor SOURCES Scripts/" << clsName << ".cpp)\n\n"
                    << "class " << clsName << " final : public sos::Behavior {\n"
                    << "    float speed_ = 1.0f;\n"
                    << "  public:\n"
                    << "    explicit " << clsName
                    << "(const sos::BehaviorRegistry::PropertyMap &p);\n"
                    << "    void onStart() override;\n"
                    << "    void onUpdate(double dt) override;\n"
                    << "};\n";
            }
            if (!std::filesystem::exists(cpp, ec)) {
                std::ofstream out(cpp, std::ios::binary);
                out << "#include \"" << clsName << ".hpp\"\n"
                    << "#include \"scene/Entity.hpp\"\n"
                    << "#include \"scene/Scene.hpp\"\n\n"
                    << "// Add this file to your CMake game target:\n"
                    << "//   add_sos_game_editor(MyGameEditor SOURCES Scripts/" << clsName << ".cpp)\n\n"
                    << clsName << "::" << clsName
                    << "(const sos::BehaviorRegistry::PropertyMap &p) {\n"
                    << "    speed_ = sos::PropertyBag{&p}.getFloat(\"speed\", 1.0f);\n"
                    << "}\n\n"
                    << "void " << clsName << "::onStart() {}\n\n"
                    << "void " << clsName << "::onUpdate(double dt) {\n"
                    << "    entity().transform().rotation.y += speed_ * float(dt);\n"
                    << "}\n\n"
                    << "SOS_REGISTER_BEHAVIOR(\"" << clsName << "\", " << clsName << ");\n";
            }
            state.toasts.push("Created Scripts/" + clsName + ".hpp/.cpp (link via add_sos_game_editor)",
                              3.5f, {0.22, 0.86, 0.62});
            state.log("Scaffolded C++ Behavior Scripts/" + clsName +
                          ".hpp/.cpp; link via add_sos_game_editor(MyEditor SOURCES Scripts/" +
                          clsName + ".cpp)",
                      EditorState::LogEntry::Level::Info);
        }
        if (ui.button("Remove Script")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<ScriptComponent>();
            commitDiscrete("Remove Script", before);
        }
        ui.endRow();
    }
}

} // namespace sos::editor
