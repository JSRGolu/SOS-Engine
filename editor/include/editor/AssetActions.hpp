#pragma once
#include "assets/AssetCache.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorState.hpp"
#include "editor/ProjectWorkspace.hpp"
#include "editor/UndoStack.hpp"
#include "editor/ViewportPicker.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <string>
#include <string_view>

namespace sos::editor {

enum class MaterialTextureSlot : std::uint8_t {
    Albedo = 0,
    Normal,
    Height,
    Roughness,
    Ao,
    Emissive
};

/// Headless asset actions connecting Assets Window, Viewport Drop, Inspector, and UndoStack.
namespace AssetActions {

/// Raycasts existing scene geometry or falls back to y=0 ground plane, with optional Grid Snap.
Vec3 computeViewportDropPosition(const Scene &scene, const ViewportPicker &picker,
                                 const EditorCamera &cam, double localX, double localY,
                                 const FrameSize &vpFrame, bool snapEnabled, float snapStep);

/// Spawns a .glb/.gltf/.obj model from `relPath` into `scene` at `spawnPos`, recording Undo.
std::uint64_t spawnModelAsset(Scene &scene, UndoStack &undo, EditorState &state,
                              const ProjectWorkspace &ws, AssetCache &assets,
                              std::string_view relPath, Vec3 spawnPos = {},
                              std::uint64_t parentId = 0);

/// Instantiates a .sosprefab.json subtree at `spawnPos`, recording Undo.
std::uint64_t instantiatePrefabAsset(Scene &scene, UndoStack &undo, EditorState &state,
                                     const ProjectWorkspace &ws, AssetCache &assets,
                                     std::string_view relPath, Vec3 spawnPos = {},
                                     std::uint64_t parentId = 0);

/// Saves `entityId` (and all children) to `Prefabs/<name>.sosprefab.json`. Returns relative path.
std::string saveSelectionAsPrefab(const Scene &scene, const ProjectWorkspace &ws,
                                  std::uint64_t entityId, std::string_view customName = {});

/// Creates a new reusable Material Asset `.sosmat.json` in `Assets/Materials/`. Returns relative path.
std::string createMaterialAsset(const ProjectWorkspace &ws, std::string_view name,
                                int presetIndex = 0);

/// Saves an entity's current MaterialAsset to a reusable `.sosmat.json` file. Returns relative path.
std::string saveEntityMaterialAsAsset(const Scene &scene, const ProjectWorkspace &ws,
                                      std::uint64_t entityId, std::string_view name = {});

/// Applies a `.sosmat.json` material asset to `entityId`, recording Undo.
bool applyMaterialAssetToEntity(Scene &scene, UndoStack &undo, EditorState &state,
                                const ProjectWorkspace &ws, AssetCache &assets,
                                std::uint64_t entityId, std::string_view relMatPath);

/// Assigns (or clears when `relTexPath` is empty) one of the 6 PBR texture slots on `entityId`.
bool assignTextureToMaterialSlot(Scene &scene, UndoStack &undo, EditorState &state,
                                 const ProjectWorkspace &ws, AssetCache &assets,
                                 std::uint64_t entityId, MaterialTextureSlot slot,
                                 std::string_view relTexPath);

/// Assigns a `.wav` audio clip to `entityId` (creating AudioSourceComponent if absent), recording Undo.
bool assignAudioToEntity(Scene &scene, UndoStack &undo, EditorState &state,
                         const ProjectWorkspace &ws, AssetCache &assets, std::uint64_t entityId,
                         std::string_view relAudioPath);

} // namespace AssetActions
} // namespace sos::editor
