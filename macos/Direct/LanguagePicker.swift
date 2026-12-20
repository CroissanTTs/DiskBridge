// SPDX-License-Identifier: MIT
import AppKit

/// Language names stay recognizable even when the current UI is unfamiliar.
@MainActor final class LanguagePicker: NSPopUpButton {
    var onSelect: ((AppLanguage) -> Void)?

    init() {
        super.init(frame: .zero, pullsDown: false)
        identifier = .init("interfaceLanguage")
        target = self
        action = #selector(changed)
        setContentCompressionResistancePriority(.required, for: .horizontal)
        addItems(withTitles: AppLanguage.allCases.map { option in
            switch option {
            case .system: AppLanguage.system(.systemLanguage)
            case .simplified: "简体中文"
            case .traditional: "繁體中文"
            case .english: "English"
            }
        })
    }

    required init?(coder: NSCoder) { nil }

    func display(_ selection: AppLanguage) {
        // This can run inside the selection callback. Keep the tracked menu
        // items alive and update only the localized title and selection.
        let choices = AppLanguage.allCases
        if let index = choices.firstIndex(of: .system) {
            item(at: index)?.title = selection(.systemLanguage)
        }
        selectItem(at: choices.firstIndex(of: selection) ?? 0)
        setAccessibilityLabel(selection(.interfaceLanguage))
        toolTip = selection(.languageHint)
    }

    @objc private func changed() {
        let index = indexOfSelectedItem
        let choices = AppLanguage.allCases
        if choices.indices.contains(index) { onSelect?(choices[index]) }
    }
}
