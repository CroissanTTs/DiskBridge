// SPDX-License-Identifier: MIT
import AppKit

@main
struct Application {
    @MainActor static func main(){
        let app=NSApplication.shared
        app.setActivationPolicy(.accessory)
        let delegate=Tray()
        app.delegate=delegate
        withExtendedLifetime(delegate){app.run()}
    }
}
