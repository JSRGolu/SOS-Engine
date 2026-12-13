#include "input/RelativeMouse.hpp"
#import <AppKit/AppKit.h>
#include <utility>

namespace sos {
RelativeMouse::~RelativeMouse() { capture(false); }

void RelativeMouse::capture(bool active) {
    pending = {};
    if (monitor) {
        [NSEvent removeMonitor:(id)monitor];
        monitor = nullptr;
    }
    if (!active) return;

    // SFML confines the hidden cursor. Cocoa supplies displacement independently of
    // its absolute position, even when the cursor is against the window edge.
    NSWindow* target = (NSWindow*)window.getSystemHandle();
    const auto moves = NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged |
                       NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged;
    monitor = [NSEvent addLocalMonitorForEventsMatchingMask:moves handler:^NSEvent*(NSEvent* e) {
        if (e.window == target && target.isKeyWindow) {
            pending.x += e.deltaX;
            pending.y += e.deltaY;
        }
        return e;
    }];
}

sf::Vector2<double> RelativeMouse::consume() { return std::exchange(pending, {}); }
}
