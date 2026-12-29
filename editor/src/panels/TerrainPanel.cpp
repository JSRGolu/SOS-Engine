#include "PanelCommon.hpp"
#include <algorithm>
#include <array>

namespace sos::editor {

void EditorPanels::drawTerrainTab(UiContext &ui, Scene &scene, EditorState &state, UndoStack &undo,
                                  UiRect bounds, const ProjectWorkspace *ws, AssetCache *assets,
                                  TerrainBrushSettings *terrainBrush) {
    SceneSerializeOptions opt = ws ? ws->serializeOptions(assets) : SceneSerializeOptions{};
    TerrainBrushSettings localBrush{};
    TerrainBrushSettings &brush = terrainBrush ? *terrainBrush : localBrush;

    if (!ui.beginPanel("p_terrain_body", bounds.x, bounds.y, bounds.w, bounds.h, {}, 0.f,
                       &state.terrainScroll, UiPanelMode::Interactive))
        return;

    Entity tEnt = TerrainBrushTool::resolveActiveTerrain(scene, state.selectedId);
    if (!tEnt) {
        ui.sectionHeader("BLANK-CANVAS TERRAIN & WORLD EDITOR");
        ui.label("Create an editable flat heightfield terrain and sculpt hills, cliffs, rivers, "
                 "4-layer PBR splat textures, holes, water planes, and GPU-instanced foliage.",
                 1.2f, true);
        ui.beginRow(3, 30.f);
        static constexpr std::array<std::string_view, 4> kGridSz{"64 x 64", "128 x 128",
                                                                 "256 x 256", "512 x 512"};
        ui.dropdown("tr_new_sz", "Grid Resolution", state.newTerrainSizeIdx, kGridSz);
        ui.dragFloat("tr_new_cs", "Cell Size (m)", state.newTerrainCellSize, 0.1f, 0.25f, 8.f,
                     "%.2f");
        if (ui.button("+ Create Blank Flat Terrain", 0.f, true)) {
            createEntity(scene, undo, state, CreateEntityKind::Terrain, 0, opt);
            brush.enabled = true;
            state.toasts.push("Blank flat terrain created - Sculpt Mode ON", 2.5f,
                              {0.22, 0.86, 0.62});
        }
        ui.endRow();
        ui.endPanel();
        return;
    }

    auto &ta = *tEnt.get<TerrainComponent>().asset;
    ui.sectionHeader("TERRAIN SCULPT & WORLD EDITOR  -  " + tEnt.name() + " (" +
                     std::to_string(ta.width) + "x" + std::to_string(ta.height) + ", " +
                     std::to_string(int(ta.worldWidth())) + "m)");

    ui.beginRow(4, 28.f);
    ui.toggle("Sculpt / Paint Brush ON", brush.enabled);
    if (ui.button("+ Spawn Water Plane")) {
        TerrainBrushTool::spawnWaterPlane(scene, undo, state, state.terrainWaterY,
                                          std::max(40.f, ta.worldWidth()));
        state.toasts.push("Spawned Water Plane");
    }
    ui.dragFloat("tr_wy", "Water Y", state.terrainWaterY, 0.1f, -50.f, 100.f, "%.2f");
    if (ui.button("Select Terrain"))
        state.selectedId = tEnt.id();
    ui.endRow();

    ui.beginRow(7, 26.f);
    auto modeBtn = [&](const char *lbl, TerrainBrushMode m) {
        if (ui.button(lbl, 0.f, brush.mode == m)) {
            brush.mode = m;
            brush.enabled = true;
        }
    };
    modeBtn("Raise/Lower", TerrainBrushMode::RaiseLower);
    modeBtn("Smooth", TerrainBrushMode::Smooth);
    modeBtn("Flatten", TerrainBrushMode::Flatten);
    modeBtn("Noise", TerrainBrushMode::Noise);
    modeBtn("Hole", TerrainBrushMode::Hole);
    modeBtn("Paint 4L", TerrainBrushMode::Paint);
    modeBtn("Foliage", TerrainBrushMode::FoliageScatter);
    ui.endRow();

    ui.beginRow(4, 36.f);
    ui.slider("Brush Radius (m)", brush.radius, 0.5f, 40.f, "%.1f");
    ui.slider("Strength", brush.strength, 0.05f, 2.0f, "%.2f");
    ui.slider("Falloff", brush.falloff, 0.05f, 0.98f, "%.2f");
    if (brush.mode == TerrainBrushMode::Flatten) {
        ui.dragFloat("tr_flty", "Target Y (Alt+Click)", brush.flattenHeight, 0.1f, -100.f, 200.f,
                     "%.2f");
    } else if (brush.mode == TerrainBrushMode::FoliageScatter) {
        ui.slider("Spacing (m)", brush.foliageSpacing, 0.5f, 12.f, "%.1f");
    } else {
        static constexpr std::array<std::string_view, 4> kLayers{"0: Grass", "1: Dirt", "2: Cliff",
                                                                 "3: Stone"};
        ui.dropdown("tr_pl", "Active Layer", brush.paintLayer, kLayers);
    }
    ui.endRow();

    if (brush.mode == TerrainBrushMode::FoliageScatter) {
        ui.beginRow(4, 28.f);
        static constexpr std::array<std::string_view, 3> kFol{"Pine Tree", "Boulder", "Stone Block"};
        ui.dropdown("tr_fk", "Prop Mesh", brush.foliageKind, kFol);
        ui.slider("Max Slope (deg)", brush.foliageMaxSlopeDeg, 5.f, 75.f, "%.0f");
        ui.checkbox("Align to Normal", brush.foliageAlignNormal);
        ui.label("LMB: Scatter | Shift+LMB: Erase", 1.1f, true);
        ui.endRow();
    } else {
        ui.separator();
        ui.sectionHeader("4-LAYER PBR SPLAT PALETTE & AUTO-PAINT HELPERS");
        static constexpr std::array<std::string_view, 8> kTexNames{
            "None", "Stone", "DirtRoad", "Grass", "CliffRock", "Brick", "Metal", "Checker"};
        ui.beginRow(4, 28.f);
        for (int li = 0; li < 4; ++li) {
            ui.pushId(500 + li);
            int tIdx = int(ta.layers[std::size_t(li)].texture);
            if (ui.dropdown("ly_tex", "L" + std::to_string(li), tIdx, kTexNames)) {
                ta.layers[std::size_t(li)].texture = ProceduralTexture(tIdx);
            }
            ui.popId();
        }
        ui.endRow();

        ui.beginRow(5, 28.f);
        if (ui.button("Fill Active Layer")) {
            TerrainBrushTool::fillLayer(scene, undo, tEnt.id(), brush.paintLayer);
            state.toasts.push("Filled terrain with Layer " + std::to_string(brush.paintLayer));
        }
        if (ui.button("Auto-Paint Cliffs")) {
            TerrainBrushTool::autoPaintSlopes(scene, undo, tEnt.id(), 2, state.terrainSlopeDeg);
            state.toasts.push("Auto-painted steep slopes with Layer 2");
        }
        ui.dragFloat("tr_slp", "Cliff Deg", state.terrainSlopeDeg, 1.f, 10.f, 70.f, "%.0f");
        if (ui.button("Auto-Paint Altitude")) {
            TerrainBrushTool::autoPaintAltitude(scene, undo, tEnt.id(), 0, 3, state.terrainAltSplitY);
            state.toasts.push("Auto-painted altitude split (L0 -> L3)");
        }
        ui.dragFloat("tr_alt", "Split Y", state.terrainAltSplitY, 0.2f, -20.f, 80.f, "%.1f");
        ui.endRow();
    }

    ui.endPanel();
}

} // namespace sos::editor
