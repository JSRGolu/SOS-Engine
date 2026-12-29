#include "PanelCommon.hpp"
#include "core/Log.hpp"
#include "editor/AssetActions.hpp"
#include <algorithm>
#include <array>

namespace sos::editor {

void EditorPanels::drawAssetsTab(UiContext &ui, Scene &scene, EditorState &state, UiRect bounds,
                                 EditorPanelActions &act, ProjectWorkspace *ws,
                                 AssetDatabase *assetDb) {
    if (!ws || !assetDb || !ws->isOpen()) {
        ui.canvas().textAligned(bounds.x + 16.f, bounds.y, bounds.w - 32.f, bounds.h,
                                "No project workspace open. Use File -> New Project or Open Project.",
                                1.25f, ui.theme().muted, TextAlign::Center, TextAlign::Center, 0.9f,
                                ui.theme().font);
        return;
    }

    constexpr float kBarH = 30.f;
    const float folderW = std::clamp(bounds.w * 0.18f, 165.f, 230.f);
    auto &c = ui.canvas();
    const auto &th = ui.theme();

    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    if (ui.buttonAt("as_imp", {bx, by, 72.f, bh}, "+ Import"))
        act.requestImportAsset = true;
    bx += 76.f;
    if (ui.buttonAt("as_newm", {bx, by, 78.f, bh}, "+ Material")) {
        std::string rel = AssetActions::createMaterialAsset(*ws, "NewMaterial", 0);
        if (!rel.empty()) {
            assetDb->refresh();
            state.selectedAssetPath = rel;
            state.toasts.push("Created " + rel);
            state.log("Created material asset: " + rel, EditorState::LogEntry::Level::Success);
        }
    }
    bx += 82.f;
    if (ui.buttonAt("as_ref", {bx, by, 66.f, bh}, "Refresh"))
        act.requestRefreshAssets = true;
    bx += 74.f;

    static constexpr std::array<std::string_view, 7> kFChips{"All", "3D",  "Tex", "Mat",
                                                             "Wav", "Scn", "Pfb"};
    for (int i = 0; i < int(kFChips.size()); ++i) {
        float cw = i == 0 ? 34.f : 38.f;
        if (ui.buttonAt("af_" + std::to_string(i), {bx, by, cw, bh}, kFChips[std::size_t(i)],
                        state.assetFilterTab == i))
            state.assetFilterTab = i;
        bx += cw + 3.f;
    }

    float searchW = std::min(220.f, std::max(90.f, bounds.x + bounds.w - bx - 14.f));
    if (searchW >= 90.f) {
        if (ui.beginPanel("as_srch_p", bounds.x + bounds.w - searchW - 8.f, bounds.y - 2.f, searchW,
                          kBarH + 4.f, {}, 0.f, nullptr, UiPanelMode::FramelessPassive)) {
            ui.textInput("as_search", {}, state.assetSearch, 48, "Search assets...");
            ui.endPanel();
        }
    }

    UiRect leftPane{bounds.x, bounds.y + kBarH, folderW, std::max(1.f, bounds.h - kBarH)};
    UiRect rightPane{bounds.x + folderW + 1.f, bounds.y + kBarH,
                     std::max(1.f, bounds.w - folderW - 1.f), std::max(1.f, bounds.h - kBarH)};

    if (ui.beginPanel("as_folders", leftPane.x, leftPane.y, leftPane.w, leftPane.h, {}, 0.f,
                      &state.assetsFolderScroll, UiPanelMode::Interactive)) {
        for (const auto &f : assetDb->folders()) {
            int depth = 0;
            for (char ch : f)
                if (ch == '/')
                    ++depth;
            std::string lbl = f.empty() ? ws->manifest().name : panel_detail::shortFileName(f);
            bool dummyOpen = true;
            ui.pushId("fld_" + f);
            auto res = ui.treeNode("f", lbl, depth, false, dummyOpen, state.activeAssetFolder == f);
            ui.popId();
            if (res.clicked)
                state.activeAssetFolder = f;
        }
        ui.endPanel();
    }

    constexpr float kFooterH = 26.f;
    const bool hasSel = !state.selectedAssetPath.empty();
    UiRect gridPane{rightPane.x, rightPane.y, rightPane.w,
                    std::max(1.f, rightPane.h - (hasSel ? kFooterH : 0.f))};

    static constexpr int kKindMap[7] = {-1,
                                        int(AssetKind::Model),
                                        int(AssetKind::Texture),
                                        int(AssetKind::Material),
                                        int(AssetKind::Audio),
                                        int(AssetKind::Scene),
                                        int(AssetKind::Prefab)};
    int kindFilter = kKindMap[std::clamp(state.assetFilterTab, 0, 6)];
    auto items = assetDb->query(state.activeAssetFolder, state.assetSearch, kindFilter);

    if (ui.beginPanel("as_grid_p", gridPane.x, gridPane.y, gridPane.w, gridPane.h, {}, 0.f,
                      &state.assetsGridScroll, UiPanelMode::Interactive)) {
        if (items.empty()) {
            ui.label("Empty folder. Drop files into project folder or click + Import.", 1.2f, true);
        } else {
            const float availW = std::max(100.f, gridPane.w - 30.f);
            const int cols = std::max(1, int(availW / 102.f));
            if (ui.beginGrid("as_grid", cols, 92.f, 8.f)) {
                for (const AssetEntry *entry : items) {
                    UiRect card = ui.allocateRect(92.f, 88.f);
                    ui.pushId("at_" + entry->relPath);
                    auto st = ui.interact("tile", card, false);
                    if (entry->kind != AssetKind::Folder) {
                        ui.beginDragSource("drag", card,
                                           {AssetDatabase::dragPayloadType(entry->kind),
                                            entry->relPath, entry->name});
                    }
                    ui.popId();

                    bool selected = (state.selectedAssetPath == entry->relPath);
                    Vec3 badgeCol = panel_detail::assetKindColor(entry->kind);
                    c.roundedRect(card.x, card.y, card.w, card.h,
                                  selected ? th.controlActive
                                           : (st.hovered ? th.controlHover : th.controlBg),
                                  0.92f, 5.f, selected ? 1.5f : 1.f,
                                  selected ? th.accent : badgeCol, selected ? 0.9f : 0.45f);

                    TextureImagePtr thumb = assetDb->thumbnailFor(*entry, *ws);
                    if (thumb && thumb->valid()) {
                        c.image(card.x + (card.w - 52.f) * 0.5f, card.y + 6.f, 52.f, 52.f, thumb,
                                {1, 1, 1}, 1.f, 4.f);
                    } else {
                        UiRect badgeR{card.x + (card.w - 52.f) * 0.5f, card.y + 10.f, 52.f, 40.f};
                        c.roundedRect(badgeR.x, badgeR.y, badgeR.w, badgeR.h, badgeCol, 0.25f, 6.f,
                                      1.2f, badgeCol, 0.78f);
                        c.textAligned(badgeR.x, badgeR.y, badgeR.w, badgeR.h,
                                      AssetDatabase::kindBadge(entry->kind), 1.35f, badgeCol,
                                      TextAlign::Center, TextAlign::Center, 1.f, th.font);
                    }

                    c.pushClip(card.x + 3.f, card.y + 62.f, card.w - 6.f, 24.f);
                    c.textAligned(card.x + 4.f, card.y + 62.f, card.w - 8.f, 22.f, entry->name,
                                  1.0f, th.text, TextAlign::Center, TextAlign::Center, 0.95f,
                                  th.font);
                    c.popClip();

                    if (st.clicked) {
                        state.selectedAssetPath = entry->relPath;
                        if (ui.input().mouseDoubleClick) {
                            if (entry->kind == AssetKind::Folder) {
                                state.activeAssetFolder = entry->relPath;
                            } else if (entry->kind == AssetKind::Model) {
                                act.requestSpawnModelPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Prefab) {
                                act.requestInstantiatePrefabPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Scene) {
                                act.requestOpenScenePath = entry->relPath;
                            } else if (entry->kind == AssetKind::Material) {
                                act.requestApplyMaterialPath = entry->relPath;
                            } else if (entry->kind == AssetKind::Audio) {
                                act.requestPreviewAudioPath = entry->relPath;
                            } else if (entry->kind == AssetKind::UiDoc) {
                                act.requestOpenUiDocPath = entry->relPath;
                            }
                        }
                    }
                }
                ui.endGrid();
            }
        }
        ui.endPanel();
    }

    if (hasSel) {
        UiRect foot{rightPane.x, gridPane.y + gridPane.h, rightPane.w, kFooterH};
        c.rect(foot.x, foot.y, foot.w, foot.h, th.headerBg, 0.95f);
        c.textAligned(foot.x + 8.f, foot.y, foot.w - 220.f, foot.h, state.selectedAssetPath, 1.05f,
                      th.muted, TextAlign::Start, TextAlign::Center, 0.95f, th.font);
        AssetKind selKind = AssetDatabase::classifyPath(state.selectedAssetPath, false);
        float ax = foot.x + foot.w - 104.f;
        if (selKind == AssetKind::Model) {
            if (ui.buttonAt("as_spw", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Spawn 3D", true))
                act.requestSpawnModelPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Prefab) {
            if (ui.buttonAt("as_pfb", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Instantiate", true))
                act.requestInstantiatePrefabPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Scene) {
            if (ui.buttonAt("as_opn", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Open Scene", true))
                act.requestOpenScenePath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Material && state.selectedId != 0 &&
                   scene.find(state.selectedId) &&
                   scene.find(state.selectedId).has<MeshComponent>()) {
            if (ui.buttonAt("as_mat", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Apply Mat", true))
                act.requestApplyMaterialPath = state.selectedAssetPath;
        } else if (selKind == AssetKind::Audio) {
            if (ui.buttonAt("as_aud", {ax, foot.y + 2.f, 96.f, kFooterH - 4.f}, "Play Audio", true))
                act.requestPreviewAudioPath = state.selectedAssetPath;
            if (ui.buttonAt("as_ast", {ax - 74.f, foot.y + 2.f, 68.f, kFooterH - 4.f}, "Stop"))
                act.requestStopAudioPreview = true;
        }
    }
}

void EditorPanels::drawConsoleTab(UiContext &ui, EditorState &state, UiRect bounds) {
    if (ui.beginPanel("p_console", bounds.x, bounds.y, bounds.w, bounds.h, {}, 0.f,
                      &state.consoleScroll, UiPanelMode::Interactive)) {
        ui.beginRow(4, 24.f);
        if (ui.button("Clear Console", 110.f)) {
            state.consoleLogs.clear();
            Log::clearEntries();
        }
        ui.checkbox("Info", state.consoleShowInfo);
        ui.checkbox("Warn", state.consoleShowWarn);
        ui.checkbox("Error", state.consoleShowError);
        ui.endRow();
        ui.separator();

        for (const auto &sp : Log::recentEntries()) {
            Vec3 col = ui.theme().text;
            const char *prefix = "[INFO] ";
            if (sp.level == sos::LogEntry::Level::Warn) {
                if (!state.consoleShowWarn) continue;
                col = ui.theme().accent;
                prefix = "[WARN] ";
            } else if (sp.level == sos::LogEntry::Level::Error) {
                if (!state.consoleShowError) continue;
                col = ui.theme().danger;
                prefix = "[ERR] ";
            } else {
                if (!state.consoleShowInfo) continue;
                prefix = sp.level == sos::LogEntry::Level::Debug ? "[DBG] " : "[INFO] ";
            }
            ui.valueRow(prefix, sp.message, col);
        }

        for (const auto &entry : state.consoleLogs) {
            Vec3 col = ui.theme().text;
            const char *prefix = "[INFO] ";
            if (entry.level == EditorState::LogEntry::Level::Success) {
                if (!state.consoleShowInfo) continue;
                col = ui.theme().success;
                prefix = "[OK] ";
            } else if (entry.level == EditorState::LogEntry::Level::Warn) {
                if (!state.consoleShowWarn) continue;
                col = ui.theme().accent;
                prefix = "[WARN] ";
            } else if (entry.level == EditorState::LogEntry::Level::Error) {
                if (!state.consoleShowError) continue;
                col = ui.theme().danger;
                prefix = "[ERR] ";
            } else if (!state.consoleShowInfo) {
                continue;
            }
            ui.valueRow(prefix, entry.message, col);
        }
        ui.endPanel();
    }
}

} // namespace sos::editor
