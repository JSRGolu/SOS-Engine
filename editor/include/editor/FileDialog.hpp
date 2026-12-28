#pragma once
#include <optional>
#include <string>

namespace sos {
class SdlWindow;
}

namespace sos::editor {

struct FileDialogResult {
    bool supported = false; // false on platforms without native picker (triggers in-app modal)
    std::optional<std::string> path; // UTF-8 path if user confirmed, nullopt if canceled
};

namespace detail {
inline sos::SdlWindow *&activeDialogWindowSlot() {
    static sos::SdlWindow *win = nullptr;
    return win;
}
} // namespace detail

inline void setActiveDialogWindow(sos::SdlWindow *win) { detail::activeDialogWindowSlot() = win; }

FileDialogResult showOpenSceneDialog(const std::string &defaultPath = {});
FileDialogResult showSaveSceneDialog(const std::string &defaultPath = {});
FileDialogResult showOpenProjectDialog(const std::string &defaultPath = {});
FileDialogResult showImportAssetDialog(const std::string &defaultPath = {});

} // namespace sos::editor
