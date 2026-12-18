#include "editor/FileDialog.hpp"
#include "platform/SdlWindow.hpp"

namespace sos::editor {

FileDialogResult showOpenSceneDialog(const std::string &defaultPath) {
    static constexpr DialogFilter kFilters[] = {{"SOS Scene", "sos.json;json"}};
    SdlWindow dummy("Open", 1, 1, false, false);
    // Fallback headless dummy is avoided when caller uses SdlWindow directly;
    // kept here only until Phase 4 passes the active Studio SdlWindow.
    (void)dummy;
    return {false, std::nullopt};
}

FileDialogResult showSaveSceneDialog(const std::string &defaultPath) {
    (void)defaultPath;
    return {false, std::nullopt};
}

FileDialogResult showOpenProjectDialog(const std::string &defaultPath) {
    (void)defaultPath;
    return {false, std::nullopt};
}

FileDialogResult showImportAssetDialog(const std::string &defaultPath) {
    (void)defaultPath;
    return {false, std::nullopt};
}

} // namespace sos::editor
