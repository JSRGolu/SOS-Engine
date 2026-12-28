#include "editor/FileDialog.hpp"
#include "platform/SdlWindow.hpp"

namespace sos::editor {

FileDialogResult showOpenSceneDialog(const std::string &defaultPath) {
    auto *win = detail::activeDialogWindowSlot();
    if (!win)
        return {false, std::nullopt};
    static constexpr DialogFilter kFilters[] = {
        {"SOS Scene", "sos.json;json"},
        {"All Files", "*"},
    };
    return {true, win->openFileDialog(defaultPath, kFilters, 2)};
}

FileDialogResult showSaveSceneDialog(const std::string &defaultPath) {
    auto *win = detail::activeDialogWindowSlot();
    if (!win)
        return {false, std::nullopt};
    static constexpr DialogFilter kFilters[] = {
        {"SOS Scene", "sos.json;json"},
        {"All Files", "*"},
    };
    return {true, win->saveFileDialog(defaultPath, kFilters, 2)};
}

FileDialogResult showOpenProjectDialog(const std::string &defaultPath) {
    auto *win = detail::activeDialogWindowSlot();
    if (!win)
        return {false, std::nullopt};
    return {true, win->openFolderDialog(defaultPath)};
}

FileDialogResult showImportAssetDialog(const std::string &defaultPath) {
    auto *win = detail::activeDialogWindowSlot();
    if (!win)
        return {false, std::nullopt};
    static constexpr DialogFilter kFilters[] = {
        {"SOS Assets", "glb;gltf;obj;png;jpg;jpeg;tga;bmp;wav;mp3;ogg;ttf;otf;json"},
        {"All Files", "*"},
    };
    return {true, win->openFileDialog(defaultPath, kFilters, 2)};
}

} // namespace sos::editor
