#import <AppKit/AppKit.h>
#import <IOKit/hidsystem/IOLLEvent.h>
#include "input/InputHandler.hpp"
#include "input/GameWindowInput.hpp"
#include <iostream>
#include <stdexcept>
using namespace sos;

namespace {
struct Receiver final : CommandReceiver {
    Movement last;
    int jumps = 0;
    void move(Movement m) override { last = m; }
    void look(double, double) override {}
    void jump() override { ++jumps; }
    void toggleFly() override {}
    void regenerateSeeds() override {}
    void cycleEpoch() override {}
    void spawnBody() override {}
    void toggleWire() override {}
    void applySeeds(Seeds) override {}
};
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
}

int main() { @autoreleasepool { try {
    sf::Window window(sf::VideoMode(400, 250), "SOS focused keyboard check");
    NSWindow* native = (NSWindow*)window.getSystemHandle();
    [NSApp activateIgnoringOtherApps:YES];
    [native makeKeyAndOrderFront:nil];
    window.requestFocus();
    Receiver receiver;
    SeedEditor editor;
    InputHandler input(window);
    Seeds seeds;
    GameWindowInput games(window);
    WindowFrame frame;
    bool useGameInput=false, firstPerson=true;
    auto poll = [&] {
        if(useGameInput) frame=games.poll(firstPerson);
        else input.poll(receiver, editor, seeds);
    };
    for (int i=0; i<200 && !native.isKeyWindow; ++i) { poll(); sf::sleep(sf::milliseconds(10)); }
    check(native.isKeyWindow, "Window activation timed out");
    auto send = [&](NSEvent* e) { [NSApp postEvent:e atStart:NO]; poll(); };
    auto key = [&](unsigned short code, NSString* chars, NSEventType type, NSEventModifierFlags flags=0) {
        send([NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:flags
              timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:native.windowNumber
              context:nil characters:chars charactersIgnoringModifiers:chars isARepeat:NO keyCode:code]);
    };
    send([NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(32,32)
        modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:native.windowNumber
        context:nil eventNumber:1 clickCount:1 pressure:1]);
    check(input.captured(), "Mouse capture failed");
    key(49,@" ",NSEventTypeKeyDown);key(49,@" ",NSEventTypeKeyUp);
    check(receiver.jumps==1, "Space did not reach receiver");
    struct Binding {unsigned short code; NSString* chars; double forward,right;};
    for (Binding b: {Binding{13,@"w",1,0}, {0,@"a",0,-1}, {1,@"s",-1,0}, {2,@"d",0,1},
                      {126,@"",1,0}, {123,@"",0,-1}, {125,@"",-1,0}, {124,@"",0,1}}) {
        key(b.code,b.chars,NSEventTypeKeyDown);
        for(int i=0;i<4;++i){
            poll();check(receiver.last.forward==b.forward && receiver.last.right==b.right,
                         "Window key-down arrived but held movement axis was lost");
        }
        key(b.code,b.chars,NSEventTypeKeyUp);
        check(receiver.last.forward==0 && receiver.last.right==0,"Axis stuck on release");
    }
    key(56,@"",NSEventTypeFlagsChanged,NSEventModifierFlagShift|NX_DEVICELSHIFTKEYMASK);
    check(receiver.last.sprint,"Left Shift did not enable sprint");
    key(56,@"",NSEventTypeFlagsChanged);
    check(!receiver.last.sprint,"Sprint stuck on release");
    key(13,@"w",NSEventTypeKeyDown);key(53,@"\e",NSEventTypeKeyDown);
    check(!input.captured() && receiver.last.forward==0,"Escape retained movement");
    std::cout<<"PASS native window: Space, WASD, four arrows, held frames, Shift, release and Escape\n";
    useGameInput=true;
    send([NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(32,32)
        modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:native.windowNumber
        context:nil eventNumber:2 clickCount:1 pressure:1]);
    check(frame.game.captured,"Scene host capture failed");
    key(13,@"w",NSEventTypeKeyDown);poll();check(frame.game.movement.forward==1,"Scene host lost W");
    key(56,@"",NSEventTypeFlagsChanged,NSEventModifierFlagShift|NX_DEVICELSHIFTKEYMASK);
    check(frame.game.movement.sprint,"Scene host lost sprint");
    key(49,@" ",NSEventTypeKeyDown);check(frame.game.jump,"Scene host lost jump");
    key(53,@"\e",NSEventTypeKeyDown);check(!frame.game.captured && !frame.game.movement.forward,"Scene release");
    firstPerson=false;
    key(2,@"d",NSEventTypeKeyDown);check(frame.game.movement.right==1,"Arena movement");
    key(19,@"2",NSEventTypeKeyDown);check(frame.selection==1,"Scene selection");
    key(15,@"r",NSEventTypeKeyDown);check(frame.restart,"Scene restart");
    std::cout<<"PASS native game host: capture, held W, sprint, jump, Escape, arena D, selection and restart\n";
    return 0;
} catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;} } }
