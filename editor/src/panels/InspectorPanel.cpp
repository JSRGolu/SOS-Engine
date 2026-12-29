#include "PanelCommon.hpp"
#include "editor/AssetActions.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace sos::editor {

void EditorPanels::drawInspector(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                 const EditorCamera &edCam, UiRect bounds, EditorPanelActions &act,
                                 const ProjectWorkspace *ws, AssetCache *assets) {
    Entity sel = state.selectedId ? scene.find(state.selectedId) : Entity{};
    if (state.selectedId && !sel)
        state.selectedId = 0;

    std::string title = sel ? "INSPECTOR" : "SCENE SETTINGS";
    if (!ui.beginPanel("p_inspector", bounds.x, bounds.y, bounds.w, bounds.h, title, 0.f,
                       &state.inspectorScroll, UiPanelMode::Interactive))
        return;

    if (sel)
        drawEntityInspector(ui, scene, sel, state, undo, act, ws, assets);
    else
        drawSceneInspector(ui, scene, state, undo, edCam);

    ui.endPanel();
}

void EditorPanels::drawEntityInspector(UiContext &ui, Scene &scene, Entity e, EditorState &state,
                                       UndoStack &undo, EditorPanelActions &act,
                                       const ProjectWorkspace *ws, AssetCache *assets) {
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

    ui.valueRow("Entity ID", "#" + std::to_string(e.id()), ui.theme().accent);

    if (auto *tag = e.tryGet<TagComponent>())
        checkboxWithUndo("Active", tag->active, "Toggle Entity Active");

    textInputWithUndo("ins_name", "Name", e.name(), 64, "Entity", "Rename Entity");

    std::vector<std::uint64_t> parentIds{0};
    std::vector<std::string> parentLabels{"None (Root)"};
    int curParentIdx = 0;
    for (const auto &ep : scene.entities()) {
        if (ep.id() == e.id() || panel_detail::isDescendantOf(scene, ep.id(), e.id()))
            continue;
        if (ep.id() == e.parentId())
            curParentIdx = int(parentIds.size());
        parentIds.push_back(ep.id());
        parentLabels.push_back(ep.name() + " (#" + std::to_string(ep.id()) + ")");
    }
    std::vector<std::string_view> parentViews;
    parentViews.reserve(parentLabels.size());
    for (const auto &s : parentLabels)
        parentViews.push_back(s);
    if (ui.dropdown("ins_parent", "Parent", curParentIdx, parentViews)) {
        reparentEntity(scene, undo, state, e.id(), parentIds[std::size_t(curParentIdx)]);
    }

    if (ws && ws->isOpen()) {
        if (ui.button("Save as Prefab"))
            act.requestSavePrefabEntity = e.id();
    }

    ui.separator();

    // --- Transform ---
    if (ui.collapsingHeader("ch_tr", "Transform", openTransform_)) {
        auto &tr = e.transform();
        ui.vec3Field("tr_pos", "Position", tr.position, 0.05f, 0.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Move Entity");

        constexpr double kRadToDeg = 180.0 / pi;
        constexpr double kDegToRad = pi / 180.0;
        const Vec3 eulerRad = tr.orientation ? quatToEuler(*tr.orientation) : tr.rotation;
        Vec3 rotDeg{float(eulerRad.x * kRadToDeg), float(eulerRad.y * kRadToDeg),
                    float(eulerRad.z * kRadToDeg)};
        if (ui.vec3Field("tr_rot", "Rotation (deg)", rotDeg, 0.5f, 0.f)) {
            tr.rotation = {float(rotDeg.x * kDegToRad), float(rotDeg.y * kDegToRad),
                           float(rotDeg.z * kDegToRad)};
            tr.orientation.reset();
        }
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Rotate Entity");

        ui.vec3Field("tr_scl", "Scale", tr.scale, 0.02f, 1.f);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Scale Entity");

        if (ui.button("Reset Transform")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            tr.position = {};
            tr.rotation = {};
            tr.scale = {1, 1, 1};
            tr.orientation.reset();
            commitDiscrete("Reset Transform", before);
        }
    }

    // --- Mesh & Filament PBR / Toon Material ---
    if (auto *meshComp = e.tryGet<MeshComponent>();
        meshComp && ui.collapsingHeader("ch_mesh", "Mesh & Material", openMesh_)) {
        auto &m = *meshComp;
        if (m.sourceTag.rfind("asset:", 0) == 0) {
            ui.valueRow("Model Mesh", panel_detail::shortFileName(m.sourceTag.substr(6)),
                        ui.theme().accent);
        } else {
            static constexpr std::array<std::string_view, 4> kPrims{"Cube", "Sphere", "Plane",
                                                                    "Cylinder"};
            int primIdx = panel_detail::detectPrimitiveIndex(m);
            if (ui.dropdown("m_prim", "Primitive", primIdx, kPrims)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                panel_detail::assignPrimitive(m, primIdx);
                commitDiscrete("Change Primitive", before);
            }
        }
        checkboxWithUndo("Visible", m.visible, "Toggle Visible");
        checkboxWithUndo("Casts Shadow", m.castsShadow, "Toggle Shadow");
        checkboxWithUndo("Double Sided", m.doubleSided, "Toggle Double Sided");
        ui.colorPicker("m_tint", "Tint", m.tint);
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Tint");

        ui.dragFloat("m_em", "Emission", m.emission, 0.05f, 0.f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Emission");

        ui.dragFloat("m_maxd", "Max Draw Dist", m.maxDrawDistance, 0.5f, 0.f, 5000.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Draw Dist");

        if (ws && assets) {
            UiRect matSlot = ui.allocateRect(0.f, 26.f);
            std::string matLbl =
                (m.material && !m.material->sourcePath.empty())
                    ? panel_detail::shortFileName(m.material->sourcePath)
                    : "Drop .sosmat.json here";
            ui.canvas().roundedRect(matSlot.x, matSlot.y, matSlot.w, matSlot.h,
                                    ui.theme().controlBg, 0.9f, 4.f, 1.f, ui.theme().border, 0.3f);
            ui.canvas().textAligned(matSlot.x + 8.f, matSlot.y, matSlot.w - 16.f, matSlot.h,
                                    "Mat Asset: " + matLbl,
                                    panel_detail::uiTextScale(ui.theme(), 1.1f),
                                    ui.theme().accent, TextAlign::Start, TextAlign::Center, 0.95f,
                                    ui.theme().font);
            if (auto dropped = ui.acceptDragDrop(matSlot, "asset:material")) {
                AssetActions::applyMaterialAssetToEntity(scene, undo, state, *ws, *assets, e.id(),
                                                         dropped->data);
            }
        }

        if (!m.material) {
            if (ui.button("+ Create PBR Material")) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                m.material = std::make_shared<MaterialAsset>();
                commitDiscrete("Add Material", before);
            }
        } else if (ui.collapsingHeader("ch_mat", "Filament Material", openMaterial_)) {
            auto mat = panel_detail::cloneMaterial(m.material);
            bool matMutated = false;

            static constexpr std::array<std::string_view, 9> kPresets{
                "Apply Preset...", "Stone", "Grass",  "Metal",      "Water",
                "Glass",           "Hologram", "Stylized Toon", "Car Paint"};
            int presetIdx = 0;
            if (ui.dropdown("mat_pre", "Preset", presetIdx, kPresets) && presetIdx > 0) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                switch (presetIdx) {
                case 1: m.material = MaterialAsset::stone(); break;
                case 2: m.material = MaterialAsset::grass(); break;
                case 3: m.material = MaterialAsset::metal(); break;
                case 4: m.material = MaterialAsset::water(); break;
                case 5: m.material = MaterialAsset::glass(); break;
                case 6: m.material = MaterialAsset::hologram(); break;
                case 7: m.material = MaterialAsset::toon(); break;
                case 8: m.material = MaterialAsset::carPaint(); break;
                default: break;
                }
                commitDiscrete("Material Preset", before);
                mat = panel_detail::cloneMaterial(m.material);
            }

            static constexpr std::array<std::string_view, 3> kShadingModels{
                "Standard PBR", "Stylized Toon", "Unlit"};
            int smIdx = std::clamp(int(mat->shadingModel), 0, 2);
            if (ui.dropdown("mat_sm", "Shading Model", smIdx, kShadingModels)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                mat->shadingModel = ShadingModel(smIdx);
                m.material = mat;
                commitDiscrete("Change Shading Model", before);
            }

            if (ui.colorPicker("mat_base", "Base Color", mat->baseColor))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool baseFin = ui.lastItemEditFinished();

            if (ui.slider("Roughness", mat->roughness, 0.04f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool rghFin = ui.lastItemEditFinished();

            if (ui.slider("Metallic", mat->metallic, 0.f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool metFin = ui.lastItemEditFinished();

            bool coatFin = false, coatRghFin = false, reflFin = false;
            if (mat->shadingModel == ShadingModel::StandardPbr) {
                if (ui.slider("Reflectance", mat->reflectance, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                reflFin = ui.lastItemEditFinished();

                if (ui.slider("Clear Coat", mat->clearCoat, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                coatFin = ui.lastItemEditFinished();

                if (ui.slider("Coat Roughness", mat->clearCoatRoughness, 0.04f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                coatRghFin = ui.lastItemEditFinished();
            }

            bool toonFin = false;
            if (mat->shadingModel == ShadingModel::StylizedToon) {
                float stepsF = float(std::clamp(mat->toonSteps, 1, 8));
                if (ui.dragFloat("mat_tsteps", "Toon Steps", stepsF, 0.25f, 1.f, 8.f, "%.0f")) {
                    mat->toonSteps = std::clamp(int(std::lround(stepsF)), 1, 8);
                    matMutated = true;
                }
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.slider("Toon Smoothness", mat->toonSmoothness, 0.01f, 0.5f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.colorPicker("mat_stint", "Shadow Tint", mat->shadowTint))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.colorPicker("mat_rimc", "Rim Color", mat->rimColor))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.slider("Rim Strength", mat->rimStrength, 0.f, 2.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.slider("Rim Power", mat->rimPower, 0.5f, 8.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();

                if (ui.slider("Clear Coat", mat->clearCoat, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                toonFin |= ui.lastItemEditFinished();
            }

            if (ui.dragFloat("mat_em", "Mat Emission", mat->emission, 0.05f, 0.f, 50.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool emFin = ui.lastItemEditFinished();

            if (ui.colorPicker("mat_ec", "Emissive Color", mat->emissiveColor))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool ecFin = ui.lastItemEditFinished();

            if (ui.dragFloat("mat_uv", "UV Scale", mat->uvScale, 0.05f, 0.05f, 50.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool uvFin = ui.lastItemEditFinished();

            static constexpr std::array<std::string_view, 8> kTexNames{
                "None", "Stone", "DirtRoad", "Grass", "CliffRock", "Brick", "Metal", "Checker"};
            int texIdx = int(mat->texture);
            if (ui.dropdown("mat_tex", "Procedural Tex", texIdx, kTexNames)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                mat->texture = ProceduralTexture(texIdx);
                m.material = mat;
                commitDiscrete("Change Texture", before);
            }
            {
                bool val = mat->metallicRoughnessPacked;
                if (ui.checkbox("Packed MR Map", val)) {
                    std::string before = recordUndo ? SceneSerializer::serializeEntity(e, assetRoot)
                                                    : std::string{};
                    mat->metallicRoughnessPacked = val;
                    m.material = mat;
                    commitDiscrete("Toggle Packed MR", before);
                }
            }

            if (ui.slider("Normal Strength", mat->normalStrength, 0.f, 2.5f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool nsFin = ui.lastItemEditFinished();

            if (ui.slider("AO Strength", mat->aoStrength, 0.f, 1.f, "%.2f"))
                matMutated = true;
            if (ui.lastItemEditStarted()) beginContinuous();
            bool aoFin = ui.lastItemEditFinished();

            static constexpr std::array<std::string_view, 3> kAlpha{"Opaque", "Mask", "Blend"};
            int aIdx = int(mat->alphaMode);
            if (ui.dropdown("mat_am", "Alpha Mode", aIdx, kAlpha)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                mat->alphaMode = AlphaMode(aIdx);
                m.material = mat;
                commitDiscrete("Alpha Mode", before);
            }
            if (mat->alphaMode == AlphaMode::Mask) {
                if (ui.slider("Alpha Cutoff", mat->alphaCutoff, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                if (ui.lastItemEditFinished()) {
                    m.material = mat;
                    finishContinuous("Edit Alpha Cutoff");
                }
            }
            if (mat->alphaMode == AlphaMode::Blend) {
                if (ui.slider("Opacity", mat->opacity, 0.f, 1.f, "%.2f"))
                    matMutated = true;
                if (ui.lastItemEditStarted()) beginContinuous();
                if (ui.lastItemEditFinished()) {
                    m.material = mat;
                    finishContinuous("Edit Opacity");
                }
            }

            if (matMutated)
                m.material = mat;
            if (baseFin || rghFin || metFin || reflFin || coatFin || coatRghFin || toonFin ||
                emFin || ecFin || uvFin || nsFin || aoFin)
                finishContinuous("Edit Material");

            // 5-Channel Filament PBR Texture Drop Slots
            if (ws && assets && ui.collapsingHeader("ch_txs", "5-Channel PBR Maps", openTexSlots_)) {
                struct SlotDef {
                    const char *id;
                    const char *name;
                    MaterialTextureSlot slot;
                    const TextureImagePtr *tex;
                };
                const SlotDef slots[5] = {
                    {"tx_alb", "Albedo", MaterialTextureSlot::Albedo, &m.material->customAlbedo},
                    {"tx_nrm", "Normal", MaterialTextureSlot::Normal, &m.material->customNormal},
                    {"tx_rgh", "Rough/MR", MaterialTextureSlot::Roughness, &m.material->customRoughness},
                    {"tx_ao", "AO", MaterialTextureSlot::Ao, &m.material->customAo},
                    {"tx_ems", "Emissive", MaterialTextureSlot::Emissive, &m.material->customEmissive},
                };
                for (const auto &sd : slots) {
                    UiRect sr = ui.allocateRect(0.f, 24.f);
                    float clearW = (*sd.tex) ? 42.f : 0.f;
                    UiRect dropR{sr.x, sr.y, std::max(40.f, sr.w - clearW - (clearW > 0 ? 4.f : 0.f)),
                                 sr.h};
                    ui.canvas().roundedRect(dropR.x, dropR.y, dropR.w, dropR.h,
                                            ui.theme().controlBg, 0.9f, 3.f, 1.f, ui.theme().border,
                                            0.25f);
                    std::string val = (*sd.tex)
                                          ? ((*sd.tex)->sourcePath.empty()
                                                 ? "(Embedded)"
                                                 : panel_detail::shortFileName((*sd.tex)->sourcePath))
                                          : "Drop Texture";
                    ui.canvas().textAligned(dropR.x + 6.f, dropR.y, dropR.w - 12.f, dropR.h,
                                            std::string(sd.name) + ": " + val, 1.05f,
                                            (*sd.tex) ? ui.theme().text : ui.theme().muted,
                                            TextAlign::Start, TextAlign::Center, 0.95f,
                                            ui.theme().font);
                    if (auto dropped = ui.acceptDragDrop(dropR, "asset:texture")) {
                        AssetActions::assignTextureToMaterialSlot(scene, undo, state, *ws, *assets,
                                                                  e.id(), sd.slot, dropped->data);
                    }
                    if (*sd.tex) {
                        ui.pushId(sd.id);
                        if (ui.buttonAt("clr", {dropR.x + dropR.w + 4.f, sr.y, clearW, sr.h}, "Clr")) {
                            AssetActions::assignTextureToMaterialSlot(scene, undo, state, *ws,
                                                                      *assets, e.id(), sd.slot, {});
                        }
                        ui.popId();
                    }
                }
            }

            if (ws && ws->isOpen()) {
                if (ui.button("Save Material Asset (.sosmat)"))
                    act.requestSaveMaterialEntity = e.id();
            }
        }

        if (ui.button("Remove Mesh")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<MeshComponent>();
            commitDiscrete("Remove Mesh", before);
        }
    }

    // --- glTF Model (Filament gltfio) ---
    if (auto *gmPtr = e.tryGet<GltfModelComponent>();
        gmPtr && ui.collapsingHeader("ch_gltf", "glTF Model", openGltf_)) {
        auto &gm = *gmPtr;
        textInputWithUndo("gm_path", "Asset Path", gm.path, 256, "Assets/Models/model.glb",
                          "Edit glTF Path");

        if (ws) {
            UiRect dropR = ui.allocateRect(0.f, 24.f);
            ui.canvas().roundedRect(dropR.x, dropR.y, dropR.w, dropR.h, ui.theme().controlBg, 0.9f,
                                    3.f, 1.f, ui.theme().border, 0.25f);
            std::string lbl =
                gm.path.empty() ? "Drop .glb/.gltf here" : panel_detail::shortFileName(gm.path);
            ui.canvas().textAligned(dropR.x + 6.f, dropR.y, dropR.w - 12.f, dropR.h,
                                    "glTF Slot: " + lbl, 1.05f,
                                    gm.path.empty() ? ui.theme().muted : ui.theme().accent,
                                    TextAlign::Start, TextAlign::Center, 0.95f, ui.theme().font);
            if (auto dropped = ui.acceptDragDrop(dropR, "asset:model")) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                gm.path = ws->makeRelative(dropped->data);
                commitDiscrete("Assign glTF Model", before);
            }
        }

        std::vector<std::string> clipNames;
        if (state.gltfAnimationNames && !gm.path.empty())
            clipNames = state.gltfAnimationNames(gm.path);
        if (!clipNames.empty()) {
            std::vector<std::string_view> clipViews;
            clipViews.reserve(clipNames.size());
            for (const auto &cn : clipNames)
                clipViews.push_back(cn.empty() ? std::string_view("(Unnamed)") : std::string_view(cn));
            int cIdx = std::clamp(gm.activeClip, 0, int(clipViews.size()) - 1);
            if (ui.dropdown("gm_clip_dd", "Active Clip", cIdx, clipViews)) {
                std::string before = SceneSerializer::serializeEntity(e, assetRoot);
                gm.activeClip = cIdx;
                commitDiscrete("Select glTF Clip", before);
            }
        } else {
            float clipF = float(std::max(0, gm.activeClip));
            if (ui.dragFloat("gm_clip", "Active Clip", clipF, 0.25f, 0.f, 64.f, "%.0f"))
                gm.activeClip = std::max(0, int(std::lround(clipF)));
            if (ui.lastItemEditStarted()) beginContinuous();
            if (ui.lastItemEditFinished()) finishContinuous("Edit glTF Clip");
        }

        checkboxWithUndo("Visible", gm.visible, "Toggle glTF Visible");
        checkboxWithUndo("Casts Shadow", gm.castsShadow, "Toggle glTF Shadow");
        checkboxWithUndo("Playing", gm.playing, "Toggle glTF Playing");
        checkboxWithUndo("Loop", gm.loop, "Toggle glTF Loop");

        ui.dragFloat("gm_spd", "Speed", gm.speed, 0.05f, 0.f, 5.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit glTF Speed");

        ui.dragFloat("gm_blend", "Blend (s)", gm.blendDuration, 0.02f, 0.f, 5.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit glTF Blend");

        ui.slider("Time (s)", gm.time, 0.f, 30.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Scrub glTF Time");

        if (ui.button("Remove glTF Model")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<GltfModelComponent>();
            commitDiscrete("Remove glTF Model", before);
        }
    }

    // --- Camera Component ---
    if (auto *camPtr = e.tryGet<CameraComponent>();
        camPtr && ui.collapsingHeader("ch_cam", "Camera", openCamera_)) {
        auto &cam = *camPtr;
        checkboxWithUndo("Primary", cam.primary, "Toggle Primary Camera");
        ui.slider("FOV (deg)", cam.fovDeg, 20.f, 120.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Camera FOV");

        ui.dragFloat("cam_near", "Near Plane", cam.nearPlane, 0.01f, 0.01f, 50.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Camera Near");

        ui.dragFloat("cam_far", "Far Plane", cam.farPlane, 5.f, cam.nearPlane + 1.f, 20000.f, "%.0f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Camera Far");

        if (ui.button("Remove Camera")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<CameraComponent>();
            commitDiscrete("Remove Camera", before);
        }
    }

    // --- Skybox / HDRI Component ---
    if (auto *sbPtr = e.tryGet<SkyboxComponent>();
        sbPtr && ui.collapsingHeader("ch_sky", "Skybox (HDRI / IBL)", openSkybox_)) {
        auto &sb = *sbPtr;
        textInputWithUndo("sb_hdri", "HDRI Path", sb.hdriPath, 256, "Assets/Textures/sky.hdr",
                          "Edit Skybox HDRI");
        ui.slider("Intensity", sb.intensity, 0.f, 5.f, "%.2f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Skybox Intensity");

        ui.slider("Rotation (deg)", sb.rotationDeg, 0.f, 360.f, "%.1f");
        if (ui.lastItemEditStarted()) beginContinuous();
        if (ui.lastItemEditFinished()) finishContinuous("Edit Skybox Rotation");

        if (ui.button("Remove Skybox")) {
            std::string before = SceneSerializer::serializeEntity(e, assetRoot);
            e.remove<SkyboxComponent>();
            commitDiscrete("Remove Skybox", before);
        }
    }

    drawEntityPhysicsAndAiInspector(ui, scene, e, state, undo, ws, assets);
    drawEntityMediaAndScriptInspector(ui, scene, e, state, undo, act, ws, assets);

    ui.separator();

    static constexpr std::array<std::string_view, 14> kAddComps{
        "+ Add Component...", "Mesh (Cube)",      "glTF Model",           "Point Light",
        "Collider (Box)",     "RigidBody",        "Character Controller", "NavAgent",
        "Camera",             "Skybox (HDRI)",    "Particle Emitter",     "Ribbon Trail",
        "Blank Terrain",      "Audio Source"};
    static constexpr std::array<std::string_view, 15> kAddCompsAll{
        "+ Add Component...", "Mesh (Cube)",      "glTF Model",           "Point Light",
        "Collider (Box)",     "RigidBody",        "Character Controller", "NavAgent",
        "Camera",             "Skybox (HDRI)",    "Particle Emitter",     "Ribbon Trail",
        "Blank Terrain",      "Audio Source",     "Script / Behavior"};
    (void)kAddComps;
    int addChoice = 0;
    if (ui.dropdown("ins_add", {}, addChoice, kAddCompsAll) && addChoice > 0) {
        std::string before = SceneSerializer::serializeEntity(e, assetRoot);
        if (addChoice == 1 && !e.has<MeshComponent>()) {
            MeshComponent mc;
            panel_detail::assignPrimitive(mc, 0);
            mc.material = std::make_shared<MaterialAsset>();
            e.emplace<MeshComponent>(std::move(mc));
        } else if (addChoice == 2 && !e.has<GltfModelComponent>()) {
            e.emplace<GltfModelComponent>();
        } else if (addChoice == 3 && !e.has<PointLightComponent>()) {
            e.emplace<PointLightComponent>();
        } else if (addChoice == 4 && !e.has<ColliderComponent>()) {
            e.emplace<ColliderComponent>();
        } else if (addChoice == 5 && !e.has<RigidBodyComponent>()) {
            e.emplace<RigidBodyComponent>();
        } else if (addChoice == 6 && !e.has<CharacterControllerComponent>()) {
            e.emplace<CharacterControllerComponent>();
        } else if (addChoice == 7 && !e.has<NavAgentComponent>()) {
            e.emplace<NavAgentComponent>();
        } else if (addChoice == 8 && !e.has<CameraComponent>()) {
            e.emplace<CameraComponent>();
        } else if (addChoice == 9 && !e.has<SkyboxComponent>()) {
            e.emplace<SkyboxComponent>();
        } else if (addChoice == 10 && !e.has<ParticleEmitterComponent>()) {
            e.emplace<ParticleEmitterComponent>(ParticleEmitterComponent::fire());
        } else if (addChoice == 11 && !e.has<TrailComponent>()) {
            e.emplace<TrailComponent>();
        } else if (addChoice == 12 && !e.has<TerrainComponent>()) {
            TerrainComponent tc;
            tc.asset = TerrainAsset::createFlat(128, 1.0f);
            tc.terrainPath = "Assets/Terrain_" + std::to_string(e.id()) + ".sosterrain";
            tc.asset->sourcePath = tc.terrainPath;
            e.emplace<TerrainComponent>(std::move(tc));
        } else if (addChoice == 13 && !e.has<AudioSourceComponent>()) {
            e.emplace<AudioSourceComponent>();
        } else if (addChoice == 14 && !e.has<ScriptComponent>()) {
            ScriptComponent sc;
            sc.behaviorId = "ScriptRules";
            ScriptRule r;
            r.trigger = ScriptTrigger::OnUpdate;
            r.action = ScriptAction::Rotate;
            r.vecParam = {0.0, 1.0, 0.0};
            sc.rules.push_back(std::move(r));
            e.emplace<ScriptComponent>(std::move(sc));
        }
        commitDiscrete("Add Component", before);
    }
}

} // namespace sos::editor
