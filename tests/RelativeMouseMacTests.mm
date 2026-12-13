#import <AppKit/AppKit.h>
#include "input/RelativeMouse.hpp"
#include "render/Camera.hpp"
#include <iostream>
#include <stdexcept>
using namespace sos;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void pump(sf::Window& w){sf::Event event{};while(w.pollEvent(event)){}}
// This desktop integration test posts movement only to the test application's own event queue.
int main(){@autoreleasepool {try{
    sf::Window w(sf::VideoMode(641,383),"SOS idle-input check");
    NSWindow* target=(NSWindow*)w.getSystemHandle();
    [NSApp activateIgnoringOtherApps:YES];[target makeKeyAndOrderFront:nil];pump(w);
    w.requestFocus();for(int i=0;i<200&&!target.isKeyWindow;++i){pump(w);sf::sleep(sf::milliseconds(10));}
    require(target.isKeyWindow,"no key window");
    RelativeMouse m(w);w.setMouseCursorGrabbed(true);
    auto send=[&](int dx,int dy){
        NSEvent* e=[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:NSMakePoint(45,31)
            modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:target.windowNumber
            context:nil eventNumber:0 clickCount:0 pressure:0];
        CGEventRef cg=CGEventCreateCopy(e.CGEvent);
        CGEventSetIntegerValueField(cg,kCGMouseEventDeltaX,dx);
        CGEventSetIntegerValueField(cg,kCGMouseEventDeltaY,dy);
        e=[NSEvent eventWithCGEvent:cg];CFRelease(cg);
        require(e.deltaX==dx && e.deltaY==dy,"could not form local motion event");
        [NSApp postEvent:e atStart:NO];pump(w);
    };
    m.capture(true);send(9,-4);auto delta=m.consume();

    require(delta.x==9 && delta.y==-4,"first motion mismatch");
    Camera cam;cam.look(delta.x,delta.y);double yaw=cam.yaw,pitch=cam.pitch;
    int offCenter=0;auto center=sf::Vector2i(w.getSize()/2u);
    for(int f=0;f<300;++f){
        if(f%20==0)send(0,0);pump(w);delta=m.consume();cam.look(delta.x,delta.y);
        if(sf::Mouse::getPosition(w)!=center)++offCenter;
        require(yaw==cam.yaw&&pitch==cam.pitch,"stationary camera drifted");
        sf::sleep(sf::milliseconds(3));
    }
    require(offCenter>0,"test fixture never sampled an off-center pointer");
    send(7,3);m.capture(false);require(m.consume()==sf::Vector2<double>{},"capture release retained delta");
    send(4,3);m.capture(true);require(m.consume()==sf::Vector2<double>{},"recapture jump");
    send(-6,2);require(m.consume()==sf::Vector2<double>{-6,2},"movement after recapture");
    m.capture(false);w.setMouseCursorGrabbed(false);
    std::cout<<"PASS: 300 idle frames, "<<offCenter<<" off-center samples; unlock and recapture passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}}
