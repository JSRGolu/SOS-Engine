#include "PanelCommon.hpp"
#include "scene/TimeOfDay.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace sos::editor {

void EditorPanels::drawEffectsTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                  UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets) {
    constexpr float kBarH = 30.f;
    auto &c = ui.canvas();
    const auto &th = ui.theme();

    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    struct SubDef {
        const char *id;
        const char *label;
        float w;
    };
    static constexpr SubDef kSubs[4] = {
        {"fx_sub_0", "Atmosphere & IBL", 142.f},
        {"fx_sub_1", "Post-FX & Grading", 148.f},
        {"fx_sub_2", "Particles & Trails", 148.f},
        {"fx_sub_3", "Audio Mixer", 122.f},
    };
    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    for (int i = 0; i < 4; ++i) {
        if (ui.buttonAt(kSubs[i].id, {bx, by, kSubs[i].w, bh}, kSubs[i].label,
                        state.effectsSubTab == i)) {
            state.effectsSubTab = i;
            state.effectsScroll = 0.f;
        }
        bx += kSubs[i].w + 6.f;
    }

    UiRect body{bounds.x, bounds.y + kBarH, bounds.w, std::max(1.f, bounds.h - kBarH)};
    if (!ui.beginPanel("p_effects_body", body.x, body.y, body.w, body.h, {}, 0.f,
                       &state.effectsScroll, UiPanelMode::Interactive))
        return;

    if (state.effectsSubTab == 0)
        drawEffectsAtmosphere(ui, scene, state, undo);
    else if (state.effectsSubTab == 1)
        drawEffectsPostFx(ui, scene, state, undo);
    else if (state.effectsSubTab == 2)
        drawEffectsParticlesTrails(ui, scene, state, undo, ws, assets);
    else
        drawEffectsAudioDeck(ui, scene, state, undo);

    ui.endPanel();
}

void EditorPanels::drawEffectsAtmosphere(UiContext &ui, Scene &scene, EditorState &state,
                                         UndoStack &undo) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginSceneEdit = [&]() {
        if (recordUndo && !editingScene_) {
            editingScene_ = true;
            editBeforeLight_ = scene.lighting;
            editBeforeRig_ = scene.rig;
            editBeforeCamTarget_ = scene.cameraTarget;
        }
    };
    auto finishSceneEdit = [&](std::string lbl) {
        if (recordUndo && editingScene_) {
            undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                std::move(lbl), editBeforeLight_, editBeforeRig_, editBeforeCamTarget_,
                scene.lighting, scene.rig, scene.cameraTarget));
            editingScene_ = false;
        }
    };

    auto &l = scene.lighting;
    ui.sectionHeader("24-HOUR TIME OF DAY & PROCEDURAL SKY / IBL");

    int hh = int(std::floor(state.timeOfDayHour)) % 24;
    if (hh < 0) hh += 24;
    int mm = int(std::floor((state.timeOfDayHour - std::floor(state.timeOfDayHour)) * 60.0f));
    char clockBuf[32]{};
    std::snprintf(clockBuf, sizeof(clockBuf), "%02d:%02d", hh, std::clamp(mm, 0, 59));

    ui.beginRow(4, 28.f);
    auto applyPresetHour = [&](const char *lbl, float hr) {
        if (ui.button(lbl)) {
            beginSceneEdit();
            state.timeOfDayHour = hr;
            TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
            finishSceneEdit(std::string("TimeOfDay ") + lbl);
        }
    };
    applyPresetHour("Dawn (06:00)", 6.0f);
    applyPresetHour("Noon (12:30)", 12.5f);
    applyPresetHour("Sunset (18:15)", 18.25f);
    applyPresetHour("Midnight (00:00)", 0.0f);
    ui.endRow();

    ui.beginRow(2, 36.f);
    if (ui.slider(std::string("Time of Day (") + clockBuf + ")", state.timeOfDayHour, 0.f, 23.98f,
                  "%.2f h")) {
        TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
    }
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool todFin = ui.lastItemEditFinished();

    if (ui.slider("Sun Azimuth Tilt", state.timeOfDayAzimuth, -1.5f, 1.5f, "%.2f rad")) {
        TimeOfDay::apply(l, double(state.timeOfDayHour), double(state.timeOfDayAzimuth), false);
    }
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool azFin = ui.lastItemEditFinished();
    ui.endRow();
    if (todFin || azFin) finishSceneEdit("Edit Time of Day");

    ui.beginRow(3, 36.f);
    ui.slider("Sun Intensity", l.sunIntensity, 0.f, 3.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool siFin = ui.lastItemEditFinished();

    ui.slider("IBL Intensity", l.iblIntensity, 0.f, 4.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool iiFin = ui.lastItemEditFinished();

    ui.slider("IBL Rotation", l.iblRotationDeg, 0.f, 360.f, "%.1f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool irFin = ui.lastItemEditFinished();
    ui.endRow();
    if (siFin || iiFin || irFin) finishSceneEdit("Edit Sun & IBL");

    if (ui.textInput("fx_hdri", "HDRI Equirect Path", l.hdriPath, 256, "(Procedural Sky)"))
        beginSceneEdit();
    if (ui.isTextInputCommitted())
        finishSceneEdit("Edit HDRI Path");

    ui.beginRow(3, 28.f);
    ui.colorPicker("fx_sun_col", "Sun Color", l.sunColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool scFin = ui.lastItemEditFinished();

    ui.colorPicker("fx_hor_col", "Horizon", l.horizonColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hcFin = ui.lastItemEditFinished();

    ui.colorPicker("fx_zen_col", "Zenith", l.zenithColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool zcFin = ui.lastItemEditFinished();
    ui.endRow();
    if (scFin || hcFin || zcFin) finishSceneEdit("Edit Sky Colors");

    ui.beginRow(2, 28.f);
    {
        SceneLighting before = l;
        if (ui.checkbox("Dynamic Shadows", l.shadows)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Shadows", before, scene.rig, scene.cameraTarget, l, scene.rig,
                    scene.cameraTarget));
            }
        }
    }
    {
        static constexpr std::array<std::string_view, 3> kRes{"512", "1024", "2048"};
        int rIdx = l.shadowResolution >= 2048 ? 2 : (l.shadowResolution >= 1024 ? 1 : 0);
        if (ui.dropdown("fx_shres", "Shadow Map", rIdx, kRes)) {
            beginSceneEdit();
            l.shadowResolution = rIdx == 2 ? 2048u : (rIdx == 1 ? 1024u : 512u);
            finishSceneEdit("Change Shadow Resolution");
        }
    }
    ui.endRow();

    ui.separator();
    ui.sectionHeader("EXPONENTIAL HEIGHT FOG & SHADOW CASCADES");

    ui.beginRow(3, 36.f);
    ui.slider("Height Fog Density", l.heightFogDensity, 0.f, 0.25f, "%.3f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfdFin = ui.lastItemEditFinished();

    ui.slider("Fog Base Y", l.heightFogBase, -20.f, 60.f, "%.1f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfbFin = ui.lastItemEditFinished();

    ui.slider("Fog Falloff", l.heightFogFalloff, 0.01f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hffFin = ui.lastItemEditFinished();
    ui.endRow();
    if (hfdFin || hfbFin || hffFin) finishSceneEdit("Edit Height Fog");

    ui.beginRow(2, 36.f);
    ui.colorPicker("fx_fog_col", "Fog Color", l.heightFogColor);
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool hfcFin = ui.lastItemEditFinished();

    ui.slider("Env Reflections", l.environmentReflections, 0.f, 2.f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool erFin = ui.lastItemEditFinished();
    ui.endRow();
    if (hfcFin || erFin) finishSceneEdit("Edit Fog & Reflections");

    ui.beginRow(2, 36.f);
    {
        static constexpr std::array<std::string_view, 4> kCasc{"1 Cascade", "2 Cascades",
                                                               "3 Cascades", "4 Cascades"};
        int cIdx = std::clamp(l.shadowCascades - 1, 0, 3);
        if (ui.dropdown("fx_casc", "Cascades", cIdx, kCasc)) {
            beginSceneEdit();
            l.shadowCascades = cIdx + 1;
            finishSceneEdit("Change Shadow Cascades");
        }
    }
    ui.slider("Shadow Far", l.shadowFar, 20.f, 400.f, "%.0f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool srFin = ui.lastItemEditFinished();
    ui.endRow();
    if (srFin) finishSceneEdit("Edit Shadow Far");
}

void EditorPanels::drawEffectsPostFx(UiContext &ui, Scene &scene, EditorState &state,
                                     UndoStack &undo) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginSceneEdit = [&]() {
        if (recordUndo && !editingScene_) {
            editingScene_ = true;
            editBeforeLight_ = scene.lighting;
            editBeforeRig_ = scene.rig;
            editBeforeCamTarget_ = scene.cameraTarget;
        }
    };
    auto finishSceneEdit = [&](std::string lbl) {
        if (recordUndo && editingScene_) {
            undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                std::move(lbl), editBeforeLight_, editBeforeRig_, editBeforeCamTarget_,
                scene.lighting, scene.rig, scene.cameraTarget));
            editingScene_ = false;
        }
    };

    auto &p = scene.lighting.post;
    ui.sectionHeader("1-CLICK FILAMENT LOOK PRESETS");
    ui.beginRow(3, 28.f);
    if (ui.button("Neutral Studio")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 0);
        state.activeLookPreset = 0;
        finishSceneEdit("Look Preset: Neutral Studio");
    }
    if (ui.button("Fall Guys (Stylized)")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 1);
        state.activeLookPreset = 1;
        finishSceneEdit("Look Preset: Stylized");
    }
    if (ui.button("Realistic (Cinema)")) {
        beginSceneEdit();
        EditorState::applyLookPreset(scene.lighting, 2);
        state.activeLookPreset = 2;
        finishSceneEdit("Look Preset: Realistic Cinema");
    }
    ui.endRow();

    ui.sectionHeader("POST-PROCESSING & COLOR GRADING");

    ui.beginRow(4, 28.f);
    if (ui.button("Neutral PBR")) {
        beginSceneEdit();
        p = PostSettings{};
        finishSceneEdit("PostFX Neutral");
    }
    if (ui.button("Cinematic ACES")) {
        beginSceneEdit();
        p.toneMap = ToneMap::Aces;
        p.exposure = 1.08f;
        p.bloom = true;
        p.bloomThreshold = 1.10f;
        p.bloomIntensity = 0.28f;
        p.ambientOcclusion = true;
        p.aoRadius = 0.85f;
        p.aoIntensity = 0.55f;
        p.saturation = 1.08f;
        finishSceneEdit("PostFX Cinematic");
    }
    if (ui.button("Vivid Stylized")) {
        beginSceneEdit();
        p.toneMap = ToneMap::AgX;
        p.exposure = 1.12f;
        p.bloom = true;
        p.bloomThreshold = 1.0f;
        p.bloomIntensity = 0.34f;
        p.saturation = 1.28f;
        finishSceneEdit("PostFX Vivid");
    }
    if (ui.button("Moody Noir")) {
        beginSceneEdit();
        p.toneMap = ToneMap::Aces;
        p.exposure = 0.86f;
        p.bloom = true;
        p.bloomThreshold = 1.25f;
        p.bloomIntensity = 0.20f;
        p.ambientOcclusion = true;
        p.aoRadius = 1.10f;
        p.aoIntensity = 0.78f;
        p.saturation = 0.38f;
        finishSceneEdit("PostFX Moody Noir");
    }
    ui.endRow();

    ui.beginRow(3, 36.f);
    {
        static constexpr std::array<std::string_view, 4> kTM{"Clamp (None)", "Neutral PBR", "ACES",
                                                            "AgX (Filmic)"};
        int tmIdx = std::clamp(int(p.toneMap), 0, 3);
        if (ui.dropdown("fx_tm", "Tone Map", tmIdx, kTM)) {
            beginSceneEdit();
            p.toneMap = ToneMap(tmIdx);
            finishSceneEdit("Change Tone Map");
        }
    }
    ui.slider("Exposure", p.exposure, 0.2f, 3.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool expFin = ui.lastItemEditFinished();

    ui.slider("Saturation", p.saturation, 0.f, 2.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool satFin = ui.lastItemEditFinished();
    ui.endRow();
    if (expFin || satFin) finishSceneEdit("Edit Exposure/Saturation");

    ui.beginRow(3, 36.f);
    {
        SceneLighting before = scene.lighting;
        if (ui.checkbox("Enable Bloom", p.bloom)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Bloom", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.slider("Bloom Threshold", p.bloomThreshold, 0.3f, 3.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool btFin = ui.lastItemEditFinished();

    ui.slider("Bloom Intensity", p.bloomIntensity, 0.f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool biFin = ui.lastItemEditFinished();
    ui.endRow();
    if (btFin || biFin) finishSceneEdit("Edit Bloom");

    ui.beginRow(3, 36.f);
    {
        SceneLighting before = scene.lighting;
        if (ui.checkbox("Enable SSAO", p.ambientOcclusion)) {
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle SSAO", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.slider("AO Radius", p.aoRadius, 0.1f, 3.0f, "%.2f m");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool aorFin = ui.lastItemEditFinished();

    ui.slider("AO Intensity", p.aoIntensity, 0.f, 1.5f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool aoiFin = ui.lastItemEditFinished();
    ui.endRow();
    if (aorFin || aoiFin) finishSceneEdit("Edit SSAO");

    ui.beginRow(4, 36.f);
    ui.slider("Contrast", p.contrast, 0.5f, 1.6f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool cFin = ui.lastItemEditFinished();
    ui.slider("Vibrance", p.vibrance, 0.0f, 2.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool vFin = ui.lastItemEditFinished();
    ui.slider("Temperature", p.temperature, -1.0f, 1.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool tFin = ui.lastItemEditFinished();
    ui.slider("Tint", p.tint, -1.0f, 1.0f, "%.2f");
    if (ui.lastItemEditStarted()) beginSceneEdit();
    bool tiFin = ui.lastItemEditFinished();
    ui.endRow();
    if (cFin || vFin || tFin || tiFin) finishSceneEdit("Edit Filament Grading");

    ui.beginRow(4, 28.f);
    {
        bool ssr = p.ssrEnabled;
        bool vig = p.vignetteEnabled;
        bool taa = p.taaEnabled;
        bool dof = p.dofEnabled;
        bool cSsr = ui.checkbox("SSR", ssr);
        bool cVig = ui.checkbox("Vignette", vig);
        bool cTaa = ui.checkbox("TAA", taa);
        bool cDof = ui.checkbox("DoF", dof);
        if (cSsr || cVig || cTaa || cDof) {
            SceneLighting before = scene.lighting;
            p.ssrEnabled = ssr;
            p.vignetteEnabled = vig;
            p.taaEnabled = taa;
            p.dofEnabled = dof;
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<SceneSettingsCommand>(
                    "Toggle Filament PostFX", before, scene.rig, scene.cameraTarget, scene.lighting,
                    scene.rig, scene.cameraTarget));
            }
        }
    }
    ui.endRow();
}

void EditorPanels::drawEffectsParticlesTrails(UiContext &ui, Scene &scene, EditorState &state,
                                              UndoStack &undo, const ProjectWorkspace *ws,
                                              AssetCache *assets) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    const std::string_view assetRoot = ws ? std::string_view(ws->rootDir()) : std::string_view{};

    ui.beginRow(4, 28.f);
    ui.checkbox("Live Edit VFX Preview", state.previewEffectsInEdit);
    ui.checkbox("Preview Trail Orbit", state.previewTrailOrbit);
    if (ui.button("+ Particle Entity"))
        createEntity(scene, undo, state, CreateEntityKind::ParticleEmitter, 0, opt);
    if (ui.button("+ Trail Entity"))
        createEntity(scene, undo, state, CreateEntityKind::Trail, 0, opt);
    ui.endRow();

    Entity sel = state.selectedId ? scene.find(state.selectedId) : Entity{};
    if (!sel) {
        ui.separator();
        ui.label("Select an entity in Hierarchy/Viewport or spawn a Particle / Trail entity above.",
                 1.25f, true);
        return;
    }

    auto beginContinuous = [&]() {
        if (recordUndo && (!editingEntity_ || editEntityId_ != sel.id())) {
            editingEntity_ = true;
            editEntityId_ = sel.id();
            editBeforeEntityJson_ = SceneSerializer::serializeEntity(sel, assetRoot);
        }
    };
    auto finishContinuous = [&](std::string lbl) {
        if (recordUndo && editingEntity_ && editEntityId_ == sel.id()) {
            std::string after = SceneSerializer::serializeEntity(sel, assetRoot);
            if (after != editBeforeEntityJson_) {
                undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                    std::move(lbl), sel.id(), std::move(editBeforeEntityJson_), std::move(after),
                    opt));
            }
            editingEntity_ = false;
        }
    };
    auto commitDiscrete = [&](std::string lbl, const std::string &before) {
        if (!recordUndo)
            return;
        std::string after = SceneSerializer::serializeEntity(sel, assetRoot);
        if (after != before) {
            undo.pushAlreadyExecuted(std::make_unique<EntitySnapshotCommand>(
                std::move(lbl), sel.id(), before, std::move(after), opt));
        }
    };

    if (!sel.has<ParticleEmitterComponent>() && !sel.has<TrailComponent>()) {
        ui.separator();
        ui.label("Selected entity '" + sel.name() + "' has no Particle Emitter or Ribbon Trail.",
                 1.25f, true);
        ui.beginRow(2, 28.f);
        if (ui.button("+ Add Particle Emitter", 0.f, true)) {
            std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
            sel.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
            commitDiscrete("Add Particle Emitter", before);
        }
        if (ui.button("+ Add Ribbon Trail", 0.f, true)) {
            std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
            sel.emplace<TrailComponent>();
            commitDiscrete("Add Ribbon Trail", before);
        }
        ui.endRow();
        return;
    }

    if (auto *ptPtr = sel.tryGet<ParticleEmitterComponent>()) {
        auto &pt = *ptPtr;
        ui.separator();
        ui.sectionHeader("PARTICLE EMITTER  -  " + sel.name() + " (" +
                         std::to_string(pt.live.size()) + " live)");

        ui.beginRow(6, 26.f);
        auto presetBtn = [&](const char *lbl, ParticleEmitterComponent val) {
            if (ui.button(lbl)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt = std::move(val);
                commitDiscrete(std::string("Preset ") + lbl, before);
            }
        };
        presetBtn("Fire", ParticleEmitterComponent::fire());
        presetBtn("Smoke", ParticleEmitterComponent::smoke());
        presetBtn("Sparks", ParticleEmitterComponent::sparks());
        presetBtn("Fireflies", ParticleEmitterComponent::fireflies());
        presetBtn("Rain", ParticleEmitterComponent::rain());
        presetBtn("Magic Aura", ParticleEmitterComponent::magicAura());
        ui.endRow();

        ui.beginRow(4, 26.f);
        {
            bool val = pt.playing;
            if (ui.checkbox("Playing", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.playing = val;
                commitDiscrete("Toggle Particles", before);
            }
        }
        if (ui.button("Emit Burst (24)", 0.f, true))
            pt.emitBurst(24);
        if (ui.button("Restart"))
            pt.restart();
        if (ui.button("Prewarm 1.5s")) {
            WorldTransform wt = scene.worldTransform(sel, false);
            pt.prewarm(1.5, wt.position);
        }
        ui.endRow();

        ui.beginRow(3, 28.f);
        {
            static constexpr std::array<std::string_view, 4> kShp{"Point", "Sphere", "Box", "Cone"};
            int idx = int(pt.shape);
            if (ui.dropdown("fx_pt_shp", "Shape", idx, kShp)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.shape = EmitterShape(idx);
                commitDiscrete("Particle Shape", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 4> kSpr{"SoftGlow", "SmokePuff", "Spark",
                                                                  "Ring"};
            int idx = int(pt.sprite);
            if (ui.dropdown("fx_pt_spr", "Sprite", idx, kSpr)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.sprite = ParticleSprite(idx);
                commitDiscrete("Particle Sprite", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 2> kBld{"Alpha", "Additive"};
            int idx = int(pt.blend);
            if (ui.dropdown("fx_pt_bld", "Blend", idx, kBld)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                pt.blend = BlendStyle(idx);
                commitDiscrete("Particle Blend", before);
            }
        }
        ui.endRow();

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_rate", "Rate (/s)", pt.rate, 1.f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r1 = ui.lastItemEditFinished();

        float maxP = float(pt.maxParticles);
        if (ui.dragFloat("fx_pt_max", "Max Count", maxP, 4.f, 1.f, 10000.f, "%.0f"))
            pt.maxParticles = std::uint32_t(std::clamp(std::lround(maxP), 1l, 10000l));
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r2 = ui.lastItemEditFinished();

        ui.slider("Spread", pt.spread, 0.f, 3.14f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r3 = ui.lastItemEditFinished();

        ui.slider("Drag", pt.drag, 0.f, 6.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool r4 = ui.lastItemEditFinished();
        ui.endRow();
        if (r1 || r2 || r3 || r4) finishContinuous("Edit Particle Emission");

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_lmin", "Life Min", pt.lifetimeMin, 0.05f, 0.05f, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_lmax", "Life Max", pt.lifetimeMax, 0.05f, pt.lifetimeMin, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_smin", "Speed Min", pt.speedMin, 0.1f, 0.f, 60.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_smax", "Speed Max", pt.speedMax, 0.1f, pt.speedMin, 60.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool l4 = ui.lastItemEditFinished();
        ui.endRow();
        if (l1 || l2 || l3 || l4) finishContinuous("Edit Particle Lifetime/Speed");

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_pt_szs", "Size Start", pt.sizeStart, 0.02f, 0.01f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_sze", "Size End", pt.sizeEnd, 0.02f, 0.0f, 10.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_ems", "HDR Emis Start", pt.emissionStart, 0.1f, 0.f, 30.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_pt_eme", "HDR Emis End", pt.emissionEnd, 0.1f, 0.f, 30.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool s4 = ui.lastItemEditFinished();
        ui.endRow();
        if (s1 || s2 || s3 || s4) finishContinuous("Edit Particle Size/HDR");

        ui.beginRow(4, 28.f);
        ui.colorPicker("fx_pt_cs", "Color Start", pt.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool c1 = ui.lastItemEditFinished();

        ui.colorPicker("fx_pt_ce", "Color End", pt.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool c2 = ui.lastItemEditFinished();

        {
            bool val = pt.stretchWithVelocity;
            if (ui.checkbox("Velocity Stretch", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.stretchWithVelocity = val;
                commitDiscrete("Toggle Velocity Stretch", before);
            }
        }
        {
            bool val = pt.bounceFloor;
            if (ui.checkbox("Floor Bounce", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                pt.bounceFloor = val;
                commitDiscrete("Toggle Floor Bounce", before);
            }
        }
        ui.endRow();
        if (c1 || c2) finishContinuous("Edit Particle Colors");

        ui.beginRow(2, 28.f);
        ui.vec3Field("fx_pt_grav", "Gravity", pt.gravity, 0.1f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool g1 = ui.lastItemEditFinished();

        float seedF = float(pt.seed & 0xFFFFull);
        if (ui.dragFloat("fx_pt_seed", "Deterministic Seed", seedF, 1.f, 1.f, 65535.f, "%.0f"))
            pt.setSeed(std::uint64_t(std::max(1l, std::lround(seedF))));
        if (ui.lastItemEditStarted()) beginContinuous();
        bool g2 = ui.lastItemEditFinished();
        ui.endRow();
        if (g1 || g2) finishContinuous("Edit Particle Physics");
    }

    if (auto *trPtr = sel.tryGet<TrailComponent>()) {
        auto &tr = *trPtr;
        ui.separator();
        ui.sectionHeader("3D RIBBON TRAIL  -  " + sel.name() + " (" +
                         std::to_string(tr.points.size()) + " pts)");

        ui.beginRow(4, 28.f);
        {
            bool val = tr.emitting;
            if (ui.checkbox("Emitting", val)) {
                std::string before =
                    recordUndo ? SceneSerializer::serializeEntity(sel, assetRoot) : std::string{};
                tr.emitting = val;
                commitDiscrete("Toggle Trail Emitting", before);
            }
        }
        {
            static constexpr std::array<std::string_view, 2> kBld{"Alpha", "Additive"};
            int idx = int(tr.blend);
            if (ui.dropdown("fx_tr_bld", "Blend", idx, kBld)) {
                std::string before = SceneSerializer::serializeEntity(sel, assetRoot);
                tr.blend = BlendStyle(idx);
                commitDiscrete("Trail Blend", before);
            }
        }
        if (ui.button("Clear Ribbon"))
            tr.clear();
        if (ui.button(state.previewTrailOrbit ? "Stop Orbit Preview" : "Orbit Preview", 0.f,
                      state.previewTrailOrbit))
            state.previewTrailOrbit = !state.previewTrailOrbit;
        ui.endRow();

        ui.beginRow(4, 36.f);
        ui.dragFloat("fx_tr_life", "Lifetime (s)", tr.lifetime, 0.05f, 0.05f, 20.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t1 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_ws", "Width Start", tr.widthStart, 0.02f, 0.01f, 8.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t2 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_we", "Width End", tr.widthEnd, 0.02f, 0.0f, 8.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t3 = ui.lastItemEditFinished();

        ui.dragFloat("fx_tr_em", "HDR Emission", tr.emission, 0.1f, 0.f, 25.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool t4 = ui.lastItemEditFinished();
        ui.endRow();
        if (t1 || t2 || t3 || t4) finishContinuous("Edit Ribbon Trail");

        ui.beginRow(4, 28.f);
        ui.colorPicker("fx_tr_cs", "Color Start", tr.colorStart);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc1 = ui.lastItemEditFinished();

        ui.colorPicker("fx_tr_ce", "Color End", tr.colorEnd);
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc2 = ui.lastItemEditFinished();

        ui.slider("Opacity Start", tr.opacityStart, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc3 = ui.lastItemEditFinished();

        ui.slider("Opacity End", tr.opacityEnd, 0.f, 1.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        bool tc4 = ui.lastItemEditFinished();
        ui.endRow();
        if (tc1 || tc2 || tc3 || tc4) finishContinuous("Edit Trail Color/Opacity");
    }
}

void EditorPanels::drawEffectsAudioDeck(UiContext &ui, Scene &scene, EditorState &state,
                                        UndoStack &undo) {
    const bool recordUndo = (state.mode == EditorMode::Edit);
    auto beginAudioEdit = [&]() {
        if (recordUndo && !editingAudio_) {
            editingAudio_ = true;
            editBeforeAudio_ = AudioSettingsSnapshot::capture(scene.audio);
        }
    };
    auto finishAudioEdit = [&](std::string lbl) {
        if (recordUndo && editingAudio_) {
            auto after = AudioSettingsSnapshot::capture(scene.audio);
            if (after != editBeforeAudio_) {
                undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                    std::move(lbl), editBeforeAudio_, after));
            }
            editingAudio_ = false;
        }
    };

    ui.sectionHeader("AUDIO MIXER & REAL-TIME DSP TELEMETRY");

    const float peakDb = state.audioTelemetry.peakDb;
    const float peak = std::clamp((peakDb + 96.f) / 96.f, 0.f, 1.f);
    char meterTxt[96]{};
    std::snprintf(meterTxt, sizeof(meterTxt), "%s  |  %u voices  |  %.1f dB  (miniaudio)",
                  state.audioDeviceOpen ? "miniaudio LIVE" : "HEADLESS",
                  state.audioTelemetry.activeVoices, double(peakDb));

    ui.progressBar("Master Output", peak,
                   peak > 0.92f ? ui.theme().danger
                                : (peak > 0.72f ? ui.theme().accent : ui.theme().success),
                   meterTxt);

    ui.separator();

    static constexpr const char *kBusNames[audioBusCount] = {"Master", "SFX", "Music", "Ambient",
                                                             "UI"};
    ui.beginRow(5, 36.f);
    bool anyVolFin = false;
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        AudioBus bus = AudioBus(i);
        float vol = scene.audio.busVolume(bus);
        ui.pushId(int(100 + i));
        if (ui.slider(kBusNames[i], vol, 0.f, 1.5f, "%.2f"))
            scene.audio.setBusVolume(bus, vol);
        if (ui.lastItemEditStarted()) beginAudioEdit();
        if (ui.lastItemEditFinished()) anyVolFin = true;
        ui.popId();
    }
    ui.endRow();
    if (anyVolFin) finishAudioEdit("Edit Audio Bus Volume");

    ui.beginRow(5, 28.f);
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        AudioBus bus = AudioBus(i);
        bool muted = scene.audio.busMuted(bus);
        ui.pushId(int(200 + i));
        if (ui.checkbox(std::string("Mute ") + kBusNames[i], muted)) {
            auto before = AudioSettingsSnapshot::capture(scene.audio);
            scene.audio.setBusMuted(bus, muted);
            if (recordUndo) {
                undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                    std::string("Toggle Mute ") + kBusNames[i], before,
                    AudioSettingsSnapshot::capture(scene.audio)));
            }
        }
        ui.popId();
    }
    ui.endRow();

    ui.beginRow(3, 28.f);
    if (ui.button("Reset All Buses (1.0)")) {
        auto before = AudioSettingsSnapshot::capture(scene.audio);
        for (std::size_t i = 0; i < audioBusCount; ++i) {
            scene.audio.setBusVolume(AudioBus(i), 1.f);
            scene.audio.setBusMuted(AudioBus(i), false);
        }
        if (recordUndo) {
            undo.pushAlreadyExecuted(std::make_unique<AudioSettingsCommand>(
                "Reset Audio Mixer", before, AudioSettingsSnapshot::capture(scene.audio)));
        }
    }
    if (ui.button("Stop All Voices"))
        scene.audio.stopAll(0.02f, true);
    ui.valueRow("Music Track", scene.audio.isMusicPlaying() ? "Playing" : "Idle",
                scene.audio.isMusicPlaying() ? ui.theme().success : ui.theme().muted);
    ui.endRow();
}

} // namespace sos::editor
