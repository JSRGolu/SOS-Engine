#include "EditorApp.hpp"
#include <iostream>
#include <string_view>

int main(int argc, char **argv) {
    sos::editor::EditorLaunchOptions opt;
    if (argc > 0 && argv[0])
        opt.executablePath = argv[0];
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--smoke-test") {
            opt.smokeTest = true;
        } else if (arg == "--gl") {
            opt.preferOpenGl = true;
        } else if (arg == "--vulkan") {
            opt.preferOpenGl = false;
        } else if (arg == "--dump-frame" && i + 1 < argc) {
            opt.dumpFramePath = argv[++i];
        } else if (arg == "--project" && i + 1 < argc) {
            opt.projectPath = argv[++i];
        } else if (arg == "--open" && i + 1 < argc) {
            opt.openScenePath = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "SOS Studio (SosEditor)\n"
                      << "  --project <path>      Open a .sosproj file or project folder\n"
                      << "  --open <scene.json>   Open a scene file on startup\n"
                      << "  --smoke-test          Run deterministic 60-frame GPU smoke test\n";
            return 0;
        }
    }
    try {
        return sos::editor::runEditorApp(opt);
    } catch (const std::exception &ex) {
        std::cerr << "SosEditor fatal error: " << ex.what() << "\n";
        return 1;
    }
}
