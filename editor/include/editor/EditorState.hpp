#pragma once
#include "ai/NavMesh.hpp"
#include "assets/FontAsset.hpp"
#include "audio/AudioTypes.hpp"
#include "game/UiContext.hpp"
#include "game/UiDockLayout.hpp"
#include "game/UiDocument.hpp"
#include "render/FilamentRenderer.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/Scene.hpp"
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace sos::editor {

enum class EditorMode : std::uint8_t { Edit = 0, Playing, Paused };
enum class GizmoTool : std::uint8_t { Select = 0, Translate, Rotate, Scale };
enum class GizmoSpace : std::uint8_t { World = 0, Local };
enum class ThemePreset : std::uint8_t { DarkGlass = 0, Light, Minimal, HighContrast };

/// Editable Scene subclass used by SOS Studio.
class EditorScene : public Scene {
  public:
    void build() override;
    void buildDefault();
    void buildBlank();
};

/// Central serializable/inspectable state of the Studio workspace (pure headless SosEditorLib).
struct EditorState {
    EditorMode mode = EditorMode::Edit;
    GizmoTool tool = GizmoTool::Translate;
    GizmoSpace space = GizmoSpace::World;

    bool snapEnabled = false;
    float snapTranslate = 0.5f;
    float snapRotateDeg = 15.f;
    float snapScale = 0.25f;

    bool showGrid = true;
    bool wireframe = false;
    ViewportShadingMode shadingMode = ViewportShadingMode::Rendered;
    std::string backendName = "Vulkan";
    float renderScale = 1.f;
    Antialiasing antialiasing = Antialiasing::Fxaa;
    ThemePreset themePreset = ThemePreset::DarkGlass;

    FontAssetPtr uiFont;
    FontAssetPtr uiFontSmall;
    FontAssetPtr uiFontBold;

    std::uint64_t selectedId = 0;
    std::string currentScenePath;
    std::string hierarchySearch;
    std::unordered_set<std::uint64_t> expandedNodes;

    // UI dock & scroll state
    UiDockState dock{28.f, 38.f, 24.f, 260.f, 330.f, 225.f, true, true, true};
    float hierarchyScroll = 0.f;
    float inspectorScroll = 0.f;
    float assetsFolderScroll = 0.f;
    float assetsGridScroll = 0.f;
    float effectsScroll = 0.f;
    float terrainScroll = 0.f;
    float uiTreeScroll = 0.f;
    float uiPropScroll = 0.f;
    float consoleScroll = 0.f;

    // Milestone 2, 3 & 4: Bottom Dock (0=Assets, 1=Effects, 2=Terrain, 3=UI Designer, 4=Console)
    int bottomTab = 0;
    int centerMode = 0; // 0 = 3D Scene View, 1 = UI Designer Preview
    int effectsSubTab = 0; // 0 = Atmosphere, 1 = Post-FX, 2 = Particles/Trails, 3 = Audio Deck
    float timeOfDayHour = 13.5f;
    float timeOfDayAzimuth = 0.32f;
    bool previewEffectsInEdit = true;
    bool previewTrailOrbit = false;
    double trailOrbitAngle = 0.0;
    AudioTelemetry audioTelemetry{};
    bool audioDeviceOpen = false;

    // Milestone 4: Terrain Editor, Debug Overlays & Visual UI Designer state
    int newTerrainSizeIdx = 1; // 0=64, 1=128, 2=256, 3=512
    float newTerrainCellSize = 1.0f;
    float terrainWaterY = 0.0f;
    float terrainSlopeDeg = 32.f;
    float terrainAltSplitY = 3.0f;
    bool showColliders = false;
    bool showLightsOverlay = true;
    bool showAudioOverlay = false;
    bool showProbesOverlay = false;
    bool showNavGridOverlay = false;
    bool showCameraFrustum = false;
    std::shared_ptr<NavMesh> bakedNavGrid;

    std::shared_ptr<UiDocument> uiDoc;
    std::string uiDocPath;
    std::vector<int> selectedUiPath;
    int uiPreviewResIdx = 0; // 0 = 1280x720, 1 = 1920x1080, 2 = 390x844 Mobile

    std::string activeAssetFolder;
    std::string assetSearch;
    int assetFilterTab = 0; // 0=All, 1=Models, 2=Textures, 3=Materials, 4=Audio, 5=Scenes, 6=Prefabs
    std::string selectedAssetPath;
    std::uint64_t previewAudioHandle = 0;

    struct LogEntry {
        enum class Level : std::uint8_t { Info = 0, Success, Warn, Error };
        Level level = Level::Info;
        std::string message;
    };
    std::deque<LogEntry> consoleLogs;
    void log(std::string msg, LogEntry::Level lvl = LogEntry::Level::Info) {
        consoleLogs.push_back({lvl, std::move(msg)});
        if (consoleLogs.size() > 200)
            consoleLogs.pop_front();
    }

    // Telemetry shown in Toolbar / Status Bar
    float fps = 60.f;
    float frameMs = 16.6f;
    unsigned drawCalls = 0;
    unsigned triangles = 0;

    // PIE viewport focus
    bool pieViewportFocused = false;

    // Context menu & modal state
    bool hierarchyCtxOpen = false;
    std::uint64_t hierarchyCtxEntity = 0;
    UiRect hierarchyCtxRect{};

    enum class PendingAction : std::uint8_t {
        None = 0,
        NewScene,
        OpenScene,
        OpenScenePath,
        NewProject,
        OpenProject,
        ExitApp
    };
    bool unsavedModalOpen = false;
    PendingAction pendingAction = PendingAction::None;
    std::string pendingScenePath;

    bool pathModalOpen = false;
    bool pathModalIsSave = false;
    std::string pathModalBuffer;

    bool newProjectModalOpen = false;
    std::string newProjectDirBuffer;
    std::string newProjectNameBuffer = "MySosGame";

    // Milestone 5: Export Game modal state
    bool exportModalOpen = false;
    int exportModeIdx = 0; // 0 = Standalone App, 1 = C++20 CMake Project
    std::string exportTitleBuffer = "My SOS Game";
    std::string exportOutputDirBuffer;
    std::string exportStartupSceneBuffer = "Scenes/Main.sos.json";
    std::string exportUiHudBuffer;
    int exportResIdx = 0; // 0 = 1280x720, 1 = 1920x1080, 2 = 1600x900
    bool exportFullscreen = false;

    int activeLookPreset = 0; // 0=Neutral Studio, 1=Fall Guys (Stylized), 2=Realistic (Cinema)
    bool consoleShowInfo = true;
    bool consoleShowWarn = true;
    bool consoleShowError = true;

    UiToastQueue toasts;
    std::function<std::vector<std::string>(const std::string &)> gltfAnimationNames;

    UiTheme resolvedTheme() const;
    static void applyLookPreset(SceneLighting &lighting, int presetIdx);
};

} // namespace sos::editor
