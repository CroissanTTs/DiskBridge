// SPDX-License-Identifier: MIT
// AppKit support for the independent lab client only.
#pragma once
#import <AppKit/AppKit.h>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <future>
#include <string>
#include <unistd.h>

namespace dbbench {
inline void launchAccessory(NSApplication* app){
    // No idle Dock icon or foreground app unless a real chooser is needed.
    [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [app finishLaunching];
}
// The initial open can block on the macOS network-volume prompt. Keep
// dispatching AppKit events both there and during the longer I/O run.
inline void pump(NSApplication* app){
    @autoreleasepool{
        NSEvent* event=[app nextEventMatchingMask:NSEventMaskAny
                        untilDate:[NSDate dateWithTimeIntervalSinceNow:0.10]
                           inMode:NSDefaultRunLoopMode dequeue:YES];
        if(event)[app sendEvent:event];
    }
}
inline int checkAccess(NSApplication* app,const std::string& path){
    auto task=std::async(std::launch::async,[path]{
        int fd=open(path.c_str(),O_CLOEXEC|O_DIRECTORY|O_RDONLY|O_NOFOLLOW);
        if(fd<0)return errno;
        close(fd);
        return 0;
    });
    while(task.wait_for(std::chrono::seconds(0))!=std::future_status::ready)pump(app);
    return task.get();
}
}
