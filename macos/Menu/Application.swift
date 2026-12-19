// SPDX-License-Identifier: MIT
import AppKit

@main
struct Application {
    @MainActor static func main(){
        #if DISKBRIDGE_DIRECT
        if CommandLine.arguments.count == 2 && CommandLine.arguments[1] == Startup.removalArgument {
            guard getuid() != 0, Startup.unregisterForRemoval() else { exit(1) }
            return
        }
        #endif
        let app=NSApplication.shared
        app.setActivationPolicy(.accessory)
        let delegate=Tray()
        app.delegate=delegate
        withExtendedLifetime(delegate){app.run()}
    }
}
