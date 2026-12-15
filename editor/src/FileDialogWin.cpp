#include "editor/FileDialog.hpp"
#include <windows.h>
#include <commdlg.h>
#include <vector>

namespace sos::editor {
namespace {

std::wstring utf8ToWide(const std::string &s) {
    if (s.empty())
        return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring out(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

std::string wideToUtf8(const std::wstring &w) {
    if (w.empty())
        return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string out(std::size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

FileDialogResult showOpenSceneDialog(const std::string &defaultPath) {
    wchar_t fileBuf[4096]{};
    std::wstring init = utf8ToWide(defaultPath);
    if (!init.empty() && init.size() < 4095)
        wcsncpy_s(fileBuf, init.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"SOS Scene (*.sos.json;*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = DWORD(std::size(fileBuf));
    ofn.lpstrTitle = L"Open SOS Scene";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn))
        return {true, wideToUtf8(fileBuf)};
    return {true, std::nullopt};
}

FileDialogResult showSaveSceneDialog(const std::string &defaultPath) {
    wchar_t fileBuf[4096]{};
    std::wstring init = utf8ToWide(defaultPath);
    if (!init.empty() && init.size() < 4095)
        wcsncpy_s(fileBuf, init.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"SOS Scene (*.sos.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = DWORD(std::size(fileBuf));
    ofn.lpstrDefExt = L"json";
    ofn.lpstrTitle = L"Save SOS Scene";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetSaveFileNameW(&ofn))
        return {true, wideToUtf8(fileBuf)};
    return {true, std::nullopt};
}

FileDialogResult showOpenProjectDialog(const std::string &defaultPath) {
    wchar_t fileBuf[4096]{};
    std::wstring init = utf8ToWide(defaultPath);
    if (!init.empty() && init.size() < 4095)
        wcsncpy_s(fileBuf, init.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"SOS Project (*.sosproj)\0*.sosproj\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = DWORD(std::size(fileBuf));
    ofn.lpstrTitle = L"Open SOS Project";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn))
        return {true, wideToUtf8(fileBuf)};
    return {true, std::nullopt};
}

FileDialogResult showImportAssetDialog(const std::string &defaultPath) {
    wchar_t fileBuf[4096]{};
    std::wstring init = utf8ToWide(defaultPath);
    if (!init.empty() && init.size() < 4095)
        wcsncpy_s(fileBuf, init.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"SOS Assets (*.glb;*.gltf;*.obj;*.png;*.jpg;*.wav;*.ttf;*.json)\0"
                      L"*.glb;*.gltf;*.obj;*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.wav;*.ttf;*.otf;*.json\0"
                      L"All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = DWORD(std::size(fileBuf));
    ofn.lpstrTitle = L"Import Asset into Project";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn))
        return {true, wideToUtf8(fileBuf)};
    return {true, std::nullopt};
}

} // namespace sos::editor
