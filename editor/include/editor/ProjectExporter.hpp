#pragma once
#include "editor/ProjectWorkspace.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/Scene.hpp"
#include <cstddef>
#include <string>
#include <string_view>

namespace sos::editor {

enum class ExportMode : std::uint8_t {
    StandaloneApp = 0,  // Copies SosRuntime + game.sos.json + project assets into a ready-to-run folder
    CppCMakeProject = 1 // Emits a clean C++20 CMake project + main.cpp + CustomBehaviors.hpp + assets
};

struct ExportOptions {
    ExportMode mode = ExportMode::StandaloneApp;
    std::string gameTitle = "My SOS Game";
    std::string version = "1.0.0";
    std::string startupScene = "Scenes/Main.sos.json";
    std::string uiHudPath;
    std::string outputDir;
    std::string runtimeBinaryPath; // Optional explicit path to SosRuntime(.exe)
    std::string engineCorePath;    // Optional path to Starta-Engine-Core for C++ CMake export
    unsigned width = 1280;
    unsigned height = 720;
    bool fullscreen = false;
    bool vsync = true;
    Antialiasing antialiasing = Antialiasing::Fxaa;
    bool requireRuntimeBinary = false; // If true, StandaloneApp fails when SosRuntime binary is missing
};

struct ExportResult {
    bool ok = false;
    std::string outputPath;
    std::string executablePath;
    std::string manifestPath;
    std::size_t filesCopied = 0;
    std::string error;
    explicit operator bool() const { return ok; }
};

/// Packages a SOS Studio workspace into a standalone runnable game or C++20 CMake project (pure SosEditorLib).
class ProjectExporter {
  public:
    static std::string sanitizeFileName(std::string_view name);

    /// Locates SosRuntime(.exe) adjacent to `editorExePath` or in common build directories.
    static std::string locateRuntimeBinary(std::string_view editorExePath = {});

    static ExportResult exportGame(const ProjectWorkspace &workspace, const ExportOptions &options,
                                   const Scene *activeScene = nullptr,
                                   std::string_view activeSceneRelPath = {});
};

} // namespace sos::editor
