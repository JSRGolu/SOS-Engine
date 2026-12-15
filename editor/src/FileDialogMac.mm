#include "editor/FileDialog.hpp"
#import <AppKit/AppKit.h>

namespace sos::editor {

FileDialogResult showOpenSceneDialog(const std::string &) {
    @autoreleasepool {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        [panel setCanChooseFiles:YES];
        [panel setCanChooseDirectories:NO];
        [panel setAllowsMultipleSelection:NO];
        [panel setTitle:@"Open SOS Scene"];
        if ([panel runModal] == NSModalResponseOK) {
            NSURL *url = [[panel URLs] firstObject];
            if (url && [url path])
                return {true, std::string([[url path] UTF8String])};
        }
        return {true, std::nullopt};
    }
}

FileDialogResult showSaveSceneDialog(const std::string &defaultPath) {
    @autoreleasepool {
        NSSavePanel *panel = [NSSavePanel savePanel];
        [panel setTitle:@"Save SOS Scene"];
        if (!defaultPath.empty())
            [panel setNameFieldStringValue:[NSString stringWithUTF8String:defaultPath.c_str()]];
        else
            [panel setNameFieldStringValue:@"scene.sos.json"];
        if ([panel runModal] == NSModalResponseOK) {
            NSURL *url = [panel URL];
            if (url && [url path])
                return {true, std::string([[url path] UTF8String])};
        }
        return {true, std::nullopt};
    }
}

FileDialogResult showOpenProjectDialog(const std::string &) {
    @autoreleasepool {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        [panel setCanChooseFiles:YES];
        [panel setCanChooseDirectories:YES];
        [panel setAllowsMultipleSelection:NO];
        [panel setTitle:@"Open SOS Project"];
        if ([panel runModal] == NSModalResponseOK) {
            NSURL *url = [[panel URLs] firstObject];
            if (url && [url path])
                return {true, std::string([[url path] UTF8String])};
        }
        return {true, std::nullopt};
    }
}

FileDialogResult showImportAssetDialog(const std::string &) {
    @autoreleasepool {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        [panel setCanChooseFiles:YES];
        [panel setCanChooseDirectories:NO];
        [panel setAllowsMultipleSelection:NO];
        [panel setTitle:@"Import Asset"];
        if ([panel runModal] == NSModalResponseOK) {
            NSURL *url = [[panel URLs] firstObject];
            if (url && [url path])
                return {true, std::string([[url path] UTF8String])};
        }
        return {true, std::nullopt};
    }
}

} // namespace sos::editor
