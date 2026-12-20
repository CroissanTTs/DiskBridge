// SPDX-License-Identifier: MIT
import Foundation

@main struct LanguageCases {
    static func main() {
        let cases: [([String], AppLanguage)] = [
            (["zh"], .simplified), (["zh-Hans-CN"], .simplified), (["zh_SG"], .simplified),
            (["zh-Hant"], .traditional), (["zh-HK"], .traditional), (["zh-TW"], .traditional),
            (["zh_MO"], .traditional), (["zh-Hans-HK"], .simplified), (["zh-Hant-CN"], .traditional),
            (["en-GB", "zh-Hans"], .english), (["ja", "zh-TW"], .traditional),
            (["fr", "en-US"], .english), (["ja"], .english), ([], .english),
        ]
        for (preferences, expected) in cases {
            precondition(AppLanguage.match(preferences) == expected, "wrong locale \(preferences)")
        }
        let suite = "DiskBridge.test.language." + UUID().uuidString
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(true, forKey: "automaticExternalNTFS.fullVolume.v1.authorized")
        defaults.set(false, forKey: "showMenuBarIcon")
        let before = defaults.persistentDomain(forName: suite)! as NSDictionary
        precondition(AppLanguage.read(from: defaults) == .system)
        for choice in AppLanguage.allCases {
            choice.save(in: defaults)
            precondition(AppLanguage.read(from: defaults) == choice)
        }
        defaults.set("invalid", forKey: AppLanguage.key)
        precondition(AppLanguage.read(from: defaults) == .system)
        AppLanguage.system.save(in: defaults)
        precondition(before == defaults.persistentDomain(forName: suite)! as NSDictionary)
        precondition(AppLanguage.allCases.count == 4)
        let name = "Data %@ 文稿 100% %lld"
        let phrase = Phrase.diskEjected(name)
        for language in AppLanguage.allCases {
            precondition(language(phrase).contains(name))
        }
        precondition(AppLanguage.english(.readWrite) == "Read & Write")
        precondition(AppLanguage.traditional(.readWrite) == "可讀寫")
        precondition(AppLanguage.simplified(.readWrite) == "可读写")
        precondition(AppLanguage.english(.volumeCount(1)) == "1 external volume connected")
        precondition(AppLanguage.english(.volumeCount(2)) == "2 external volumes connected")
        print("PASS language matching, English fallback, setting isolation, plural counts and literal volume names")
    }
}
