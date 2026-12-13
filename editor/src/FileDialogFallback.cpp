#include "editor/FileDialog.hpp"

namespace sos::editor {

FileDialogResult showOpenSceneDialog(const std::string &) { return {false, std::nullopt}; }
FileDialogResult showSaveSceneDialog(const std::string &) { return {false, std::nullopt}; }

} // namespace sos::editor
