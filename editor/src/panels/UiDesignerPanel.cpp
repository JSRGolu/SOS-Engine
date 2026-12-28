#include "PanelCommon.hpp"
#include "assets/AssetPaths.hpp"
#include <algorithm>
#include <array>
#include <filesystem>

namespace sos::editor {
namespace {

std::shared_ptr<UiDocument> makeStarterUiDoc() {
    auto doc = std::make_shared<UiDocument>();
    doc->themeName = "darkGlass";

    UiNode root;
    root.type = UiNodeType::Panel;
    root.id = "hud_main";
    root.title = "GAME HUD";
    root.anchor = UiAnchor::TopLeft;
    root.w = 290.f;
    root.h = 220.f;
    root.offsetX = 24.f;
    root.offsetY = 24.f;

    UiNode lbl;
    lbl.type = UiNodeType::Label;
    lbl.id = "lbl_title";
    lbl.text = "SOS UI v2 Live Designer";

    UiNode bar;
    bar.type = UiNodeType::ProgressBar;
    bar.id = "hp_bar";
    bar.label = "Health";
    bar.floatValue = 0.78f;

    UiNode sld;
    sld.type = UiNodeType::Slider;
    sld.id = "vol_slider";
    sld.label = "Master Volume";
    sld.floatValue = 0.8f;
    sld.minValue = 0.f;
    sld.maxValue = 1.f;

    UiNode btn;
    btn.type = UiNodeType::Button;
    btn.id = "btn_play";
    btn.label = "Resume Game";
    btn.highlighted = true;

    root.children.push_back(std::move(lbl));
    root.children.push_back(std::move(bar));
    root.children.push_back(std::move(sld));
    root.children.push_back(std::move(btn));
    doc->nodes.push_back(std::move(root));
    return doc;
}

UiNode *resolveUiNode(std::vector<UiNode> &roots, const std::vector<int> &path) {
    if (path.empty())
        return nullptr;
    std::vector<UiNode> *curList = &roots;
    UiNode *cur = nullptr;
    for (int idx : path) {
        if (idx < 0 || std::size_t(idx) >= curList->size())
            return nullptr;
        cur = &(*curList)[std::size_t(idx)];
        curList = &cur->children;
    }
    return cur;
}

bool removeUiNode(std::vector<UiNode> &roots, const std::vector<int> &path) {
    if (path.empty())
        return false;
    std::vector<UiNode> *curList = &roots;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        int idx = path[i];
        if (idx < 0 || std::size_t(idx) >= curList->size())
            return false;
        curList = &(*curList)[std::size_t(idx)].children;
    }
    int last = path.back();
    if (last < 0 || std::size_t(last) >= curList->size())
        return false;
    curList->erase(curList->begin() + last);
    return true;
}

const char *uiTypeShort(UiNodeType t) {
    switch (t) {
    case UiNodeType::Panel: return "Panel";
    case UiNodeType::Modal: return "Modal";
    case UiNodeType::VStack: return "VStack";
    case UiNodeType::HStack: return "HStack";
    case UiNodeType::Row: return "Row";
    case UiNodeType::Label: return "Label";
    case UiNodeType::Button: return "Button";
    case UiNodeType::Slider: return "Slider";
    case UiNodeType::Toggle: return "Toggle";
    case UiNodeType::Checkbox: return "Checkbox";
    case UiNodeType::ProgressBar: return "ProgressBar";
    case UiNodeType::RadialGauge: return "RadialGauge";
    case UiNodeType::TextInput: return "TextInput";
    default: return "Widget";
    }
}

void drawUiTreeRec(UiContext &ui, const std::vector<UiNode> &list, std::vector<int> &curPath,
                   std::vector<int> &selectedPath, int depth) {
    for (int i = 0; i < int(list.size()); ++i) {
        const auto &n = list[std::size_t(i)];
        curPath.push_back(i);
        bool sel = (curPath == selectedPath);
        bool open = true;
        std::string caption =
            std::string("[") + uiTypeShort(n.type) + "] " + (n.id.empty() ? n.label : n.id);
        ui.pushId(i + depth * 1000);
        auto res = ui.treeNode("utn", caption, depth, !n.children.empty(), open, sel);
        ui.popId();
        if (res.clicked)
            selectedPath = curPath;
        if (!n.children.empty())
            drawUiTreeRec(ui, n.children, curPath, selectedPath, depth + 1);
        curPath.pop_back();
    }
}

} // namespace

void EditorPanels::drawUiDesignerTab(UiContext &ui, EditorState &state, UiRect bounds,
                                     ProjectWorkspace *ws, AssetDatabase *assetDb) {
    if (!state.uiDoc) {
        state.uiDoc = makeStarterUiDoc();
        state.selectedUiPath = {0};
    }
    auto &doc = *state.uiDoc;

    constexpr float kBarH = 30.f;
    auto &c = ui.canvas();
    const auto &th = ui.theme();
    c.rect(bounds.x, bounds.y, bounds.w, kBarH, th.panelBg, 0.95f);
    c.rect(bounds.x, bounds.y + kBarH - 1.f, bounds.w, 1.f, th.border, 0.18f);

    float bx = bounds.x + 8.f;
    const float by = bounds.y + 3.f;
    const float bh = kBarH - 6.f;
    if (ui.buttonAt("uid_prev", {bx, by, 134.f, bh},
                    state.centerMode == 1 ? "Preview: LIVE" : "Open Live Preview",
                    state.centerMode == 1)) {
        state.centerMode = (state.centerMode == 1) ? 0 : 1;
    }
    bx += 140.f;

    static constexpr std::array<const char *, 3> kResLbls{"1280x720", "1920x1080", "390x844"};
    for (int i = 0; i < 3; ++i) {
        if (ui.buttonAt("uid_res_" + std::to_string(i), {bx, by, 76.f, bh}, kResLbls[std::size_t(i)],
                        state.uiPreviewResIdx == i))
            state.uiPreviewResIdx = i;
        bx += 80.f;
    }

    if (ui.buttonAt("uid_new", {bx, by, 86.f, bh}, "+ Template")) {
        state.uiDoc = makeStarterUiDoc();
        state.selectedUiPath = {0};
        state.uiDocPath.clear();
        state.toasts.push("Created starter .ui.json template");
    }
    bx += 92.f;

    if (ui.buttonAt("uid_save", {bx, by, 102.f, bh}, "Save .ui.json", true)) {
        std::string target =
            !state.uiDocPath.empty()
                ? state.uiDocPath
                : (ws && ws->isOpen() ? "Assets/UI/MainHud.ui.json" : "MainHud.ui.json");
        std::string full = (ws && ws->isOpen()) ? ws->resolveUtf8(target) : target;
        auto fsPath = AssetPaths::utf8ToPath(full);
        std::error_code ec;
        if (fsPath.has_parent_path())
            std::filesystem::create_directories(fsPath.parent_path(), ec);
        if (doc.saveFile(fsPath)) {
            state.uiDocPath = ws ? ws->makeRelative(full) : target;
            if (assetDb)
                assetDb->refresh();
            state.toasts.push("Saved " + state.uiDocPath, 2.5f, {0.22, 0.86, 0.62});
            state.log("Saved UI document: " + state.uiDocPath,
                      EditorState::LogEntry::Level::Success);
        }
    }
    bx += 108.f;
    if (ui.buttonAt("uid_rst", {bx, by, 88.f, bh}, "Reset State"))
        doc.resetState();

    const float treeW = std::clamp(bounds.w * 0.28f, 220.f, 340.f);
    UiRect leftPane{bounds.x, bounds.y + kBarH, treeW, std::max(1.f, bounds.h - kBarH)};
    UiRect rightPane{bounds.x + treeW + 1.f, bounds.y + kBarH,
                     std::max(1.f, bounds.w - treeW - 1.f), std::max(1.f, bounds.h - kBarH)};

    if (ui.beginPanel("p_ui_tree", leftPane.x, leftPane.y, leftPane.w, leftPane.h, {}, 0.f,
                      &state.uiTreeScroll, UiPanelMode::Interactive)) {
        static constexpr std::array<std::string_view, 8> kAddW{
            "+ Add Widget...", "Panel", "Button", "Label", "Slider", "Toggle", "ProgressBar",
            "TextInput"};
        int wChoice = 0;
        if (ui.dropdown("uid_addw", {}, wChoice, kAddW) && wChoice > 0) {
            UiNode nw;
            int count = int(doc.nodeCount()) + 1;
            if (wChoice == 1) {
                nw.type = UiNodeType::Panel;
                nw.id = "panel_" + std::to_string(count);
                nw.title = "Panel";
                nw.anchor = UiAnchor::Center;
                nw.w = 260.f;
                nw.h = 180.f;
            } else if (wChoice == 2) {
                nw.type = UiNodeType::Button;
                nw.id = "btn_" + std::to_string(count);
                nw.label = "Action Button";
            } else if (wChoice == 3) {
                nw.type = UiNodeType::Label;
                nw.id = "lbl_" + std::to_string(count);
                nw.text = "New Label";
            } else if (wChoice == 4) {
                nw.type = UiNodeType::Slider;
                nw.id = "sld_" + std::to_string(count);
                nw.label = "Setting";
                nw.floatValue = 0.5f;
            } else if (wChoice == 5) {
                nw.type = UiNodeType::Toggle;
                nw.id = "tog_" + std::to_string(count);
                nw.label = "Enable Feature";
            } else if (wChoice == 6) {
                nw.type = UiNodeType::ProgressBar;
                nw.id = "bar_" + std::to_string(count);
                nw.label = "Stamina";
                nw.floatValue = 0.65f;
            } else if (wChoice == 7) {
                nw.type = UiNodeType::TextInput;
                nw.id = "inp_" + std::to_string(count);
                nw.label = "Player Name";
                nw.placeholder = "Type here...";
            }
            UiNode *sel = resolveUiNode(doc.nodes, state.selectedUiPath);
            if (nw.type != UiNodeType::Panel && sel &&
                (sel->type == UiNodeType::Panel || sel->type == UiNodeType::VStack ||
                 sel->type == UiNodeType::HStack || sel->type == UiNodeType::Row)) {
                sel->children.push_back(std::move(nw));
                state.selectedUiPath.push_back(int(sel->children.size()) - 1);
            } else {
                doc.nodes.push_back(std::move(nw));
                state.selectedUiPath = {int(doc.nodes.size()) - 1};
            }
            doc.resetState();
        }
        ui.separator();
        std::vector<int> curPath;
        drawUiTreeRec(ui, doc.nodes, curPath, state.selectedUiPath, 0);
        ui.endPanel();
    }

    if (ui.beginPanel("p_ui_props", rightPane.x, rightPane.y, rightPane.w, rightPane.h, {}, 0.f,
                      &state.uiPropScroll, UiPanelMode::Interactive)) {
        UiNode *sel = resolveUiNode(doc.nodes, state.selectedUiPath);
        if (!sel) {
            ui.label("Select a widget in the tree to edit its layout, text, and bindings.", 1.2f,
                     true);
        } else {
            bool mutated = false;
            ui.beginRow(3, 28.f);
            if (ui.textInput("uip_id", "ID", sel->id, 48, "widget_id"))
                mutated = true;
            static constexpr std::array<std::string_view, 4> kThms{"darkGlass", "light", "minimal",
                                                                   "highContrast"};
            int thIdx = 0;
            for (int i = 0; i < 4; ++i)
                if (doc.themeName == kThms[std::size_t(i)])
                    thIdx = i;
            if (ui.dropdown("uip_thm", "Doc Theme", thIdx, kThms)) {
                doc.themeName = std::string(kThms[std::size_t(thIdx)]);
                mutated = true;
            }
            if (ui.button("Delete Node")) {
                removeUiNode(doc.nodes, state.selectedUiPath);
                state.selectedUiPath.clear();
                doc.resetState();
                ui.endRow();
                ui.endPanel();
                return;
            }
            ui.endRow();

            ui.beginRow(2, 28.f);
            if (sel->type == UiNodeType::Panel || sel->type == UiNodeType::Modal) {
                if (ui.textInput("uip_ttl", "Title", sel->title, 64, "Panel Title"))
                    mutated = true;
            } else if (sel->type == UiNodeType::Label || sel->type == UiNodeType::WrappedText) {
                if (ui.textInput("uip_txt", "Text", sel->text, 128, "Label Text"))
                    mutated = true;
            } else {
                if (ui.textInput("uip_lbl", "Label", sel->label, 64, "Control Label"))
                    mutated = true;
            }
            if (ui.checkbox("Visible", sel->visible))
                mutated = true;
            ui.endRow();

            if (sel->type == UiNodeType::Panel || sel->type == UiNodeType::Modal) {
                ui.beginRow(4, 34.f);
                if (ui.dragFloat("uip_w", "Width", sel->w, 4.f, 60.f, 1600.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_h", "Height", sel->h, 4.f, 40.f, 1000.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_ox", "Offset X", sel->offsetX, 2.f, -800.f, 800.f, "%.0f"))
                    mutated = true;
                if (ui.dragFloat("uip_oy", "Offset Y", sel->offsetY, 2.f, -800.f, 800.f, "%.0f"))
                    mutated = true;
                ui.endRow();

                static constexpr std::array<std::string_view, 10> kAnc{
                    "TopLeft", "TopCenter", "TopRight", "CenterLeft", "Center",
                    "CenterRight", "BottomLeft", "BottomCenter", "BottomRight", "Stretch"};
                int aIdx = sel->anchor ? int(*sel->anchor) : 0;
                if (ui.dropdown("uip_anc", "Anchor", aIdx, kAnc)) {
                    sel->anchor = UiAnchor(aIdx);
                    mutated = true;
                }
            } else if (sel->type == UiNodeType::Slider || sel->type == UiNodeType::ProgressBar ||
                       sel->type == UiNodeType::RadialGauge) {
                ui.beginRow(3, 34.f);
                if (ui.slider("Default Value", sel->floatValue, sel->minValue,
                              std::max(sel->minValue + 0.01f, sel->maxValue), "%.2f"))
                    mutated = true;
                if (ui.dragFloat("uip_min", "Min", sel->minValue, 0.1f, -1000.f, 1000.f, "%.1f"))
                    mutated = true;
                if (ui.dragFloat("uip_max", "Max", sel->maxValue, 0.1f, -1000.f, 1000.f, "%.1f"))
                    mutated = true;
                ui.endRow();
            } else if (sel->type == UiNodeType::Button) {
                if (ui.checkbox("Highlighted (Accent)", sel->highlighted))
                    mutated = true;
            } else if (sel->type == UiNodeType::Toggle || sel->type == UiNodeType::Checkbox) {
                if (ui.checkbox("Default Checked", sel->boolValue))
                    mutated = true;
            }

            if (mutated)
                doc.resetState();
        }
        ui.endPanel();
    }
}

} // namespace sos::editor
