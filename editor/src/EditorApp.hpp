#pragma once
#include <string>

namespace sos::editor {

struct EditorLaunchOptions {
    std::string projectPath;
    std::string openScenePath;
    bool smokeTest = false;
    unsigned width = 1440;
    unsigned height = 900;
};

int runEditorApp(const EditorLaunchOptions &options);

} // namespace sos::editor
