// SPDX-License-Identifier: MIT
// No device APIs or global input injection. Only the lab client's own
// application-defined events and a caller-provided temporary directory.
#include "ClientEvents.hpp"
#include <iostream>
#include <thread>

int main(int argc,char** argv){
    if(argc!=2)return 1;
    @autoreleasepool{
        NSApplication* app=[NSApplication sharedApplication];
        dbbench::launchAccessory(app);
        if(app.activationPolicy!=NSApplicationActivationPolicyAccessory)return 2;
        __block int handled=0;
        id monitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskApplicationDefined
            handler:^NSEvent*(NSEvent* event){
                if(event.subtype!=942)return event;
                ++handled;
                return nil;
            }];
        for(int i=0;i<4;++i){
            [app postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
                modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:942 data1:i data2:0] atStart:NO];
        }
        // Simulate a worker blocked on an outstanding permission decision.
        std::promise<void> gate;
        auto task=std::async(std::launch::async,[&gate]{gate.get_future().wait();});
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(handled<4 && std::chrono::steady_clock::now()<deadline)dbbench::pump(app);
        gate.set_value();
        task.get();
        [NSEvent removeMonitor:monitor];
        if(handled!=4)return 3;
        for(NSWindow* w in app.windows)if(w.visible)return 4;
        const auto path=std::string(argv[1]);
        if(dbbench::checkAccess(app,path)!=0 || dbbench::checkAccess(app,path+"/absent")!=ENOENT)return 5;
        for(NSWindow* w in app.windows)if(w.visible)return 6;
        std::cout<<"PASS lab client dispatched four events while busy, no visible windows or Dock icon\n";
        return 0;
    }
}
