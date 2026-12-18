#pragma once
#include <string>

namespace sos::editor {

struct EditorLaunchOptions {
    std::string executablePath;
    std::string projectPath;
    std::string openScenePath;
    std::string dumpFramePath;
    bool smokeTest = false;
    bool preferOpenGl = false;
    unsigned width = 1440;
    unsigned height = 900;
};

int runEditorApp(const EditorLaunchOptions &options);

} // namespace sos::editor
