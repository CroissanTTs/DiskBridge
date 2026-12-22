// SPDX-License-Identifier: MIT
// This executable exists only on a disposable mounted test volume. It does
// not start a menu, a login item or a service, and cannot target /Applications.
import Foundation

@main struct TrashCase {
    static func main() {
        let bundle = Bundle.main
        let app = bundle.bundleURL.resolvingSymlinksInPath()
        let root = app.deletingLastPathComponent().deletingLastPathComponent()
        let base = root.deletingLastPathComponent()
        let temp = URL(fileURLWithPath: "/private/tmp").resolvingSymlinksInPath()
        var parent = stat(), scratch = stat()
        guard bundle.bundleIdentifier == "test.diskbridge.synthetic-removal",
              base.deletingLastPathComponent().path == temp.path, base.lastPathComponent.hasPrefix("db-trash-"),
              root.lastPathComponent == "fixture",
              InstallPlan.atDestination(app, in: root),
              lstat(root.path, &scratch) == 0, lstat(base.path, &parent) == 0,
              scratch.st_dev != parent.st_dev, parent.st_uid == getuid(), parent.st_mode & 0o077 == 0 else {
            print("Refused test bundle", bundle.bundleIdentifier ?? "unknown", app.path, root.path,
                  InstallPlan.atDestination(app, in: root), scratch.st_dev, parent.st_dev)
            exit(1)
        }
        do {
            let paths = try RemovalPaths(root: root, home: root.appendingPathComponent("test-account"), installed: true)
            guard paths.moveApp(trash: { url in
                do { try RemovalPaths.trash(url) } catch { print("Trash API error", error); throw error }
            }), !paths.matchesApp() else { throw SetupIssue.incomplete }
        } catch {
            print("Trash test did not complete", error)
            exit(1)
        }
        print("PASS running fixture moved itself to the Trash on a disposable volume")
    }
}
