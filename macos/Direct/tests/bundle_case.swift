// SPDX-License-Identifier: MIT
// This Foundation-only executable runs in a disposable fixture. It never
// starts Disk Bridge, opens System Settings or asks for disk access.
import Foundation

@main struct BundleCase {
    static func main() throws {
        let args = CommandLine.arguments
        let expected = args[1]
        let bundle = Bundle.main
        guard bundle.bundleIdentifier == "test.diskbridge.language" else { exit(2) }
        let languages = Set(AppLanguage.allCases.filter { $0 != .system }.map(\.rawValue))
        guard Set(bundle.localizations) == languages && bundle.localizations.count == languages.count else {
            print("FAIL missing or repeated bundle language", bundle.localizations)
            exit(1)
        }
        guard AppLanguage.system.resolved.rawValue == expected,
              bundle.preferredLocalizations.first == expected else {
            print("FAIL app and system language mismatch", Locale.preferredLanguages, bundle.preferredLocalizations)
            exit(1)
        }
        let url = bundle.resourceURL!.appendingPathComponent(expected + ".lproj/InfoPlist.strings")
        let info = try PropertyListSerialization.propertyList(from: Data(contentsOf: url), format: nil) as! [String: String]
        for key in ["NSNetworkVolumesUsageDescription", "NSRemovableVolumesUsageDescription"] {
            let actual = bundle.object(forInfoDictionaryKey: key) as? String
            precondition(actual != nil && actual == info[key], "wrong localized privacy prompt")
        }
    }
}
