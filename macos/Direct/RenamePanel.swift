// SPDX-License-Identifier: MIT
import AppKit

/// Short-lived, user-initiated modal. The caller revalidates the same worker
/// and mount after AppKit's nested event loop returns.
@MainActor final class RenamePanel: NSObject, NSTextFieldDelegate {
    let box = NSAlert()
    let field = NSTextField(frame: NSRect(x: 0, y: 47, width: 312, height: 26))
    let hint = NSTextField(wrappingLabelWithString: "")
    private let language: AppLanguage
    private let old: String
    private let submit: NSButton

    init(_ volume: TrayVolume, _ old: String, _ language: AppLanguage) {
        self.old = old
        self.language = language
        // The mount leaf identifies the selected Finder entry when two
        // drives have the same name. Only the raw label goes into the field.
        box.messageText = language(.renameTitle(String(volume.mount.dropFirst(9))))
        box.informativeText = language(.renameDetails)
        submit = box.addButton(withTitle: language(.renameAction))
        box.addButton(withTitle: language(.cancel))
        super.init()
        let content = NSView(frame: NSRect(x: 0, y: 0, width: 312, height: 76))
        field.stringValue = old
        field.placeholderString = language(.namePlaceholder)
        field.setAccessibilityLabel(language(.namePlaceholder))
        field.delegate = self
        field.usesSingleLineMode = true
        field.cell?.isScrollable = true
        hint.frame = NSRect(x: 0, y: 0, width: 312, height: 42)
        hint.font = .systemFont(ofSize: 11)
        content.addSubview(field)
        content.addSubview(hint)
        box.accessoryView = content
        box.window.initialFirstResponder = field
        update()
    }
    func controlTextDidChange(_ obj: Notification) { update() }
    func update() {
        let value = field.stringValue
        let units = value.utf16
        let valid = VolumeLabel.valid(value)
        let count = "\(units.count)/\(VolumeLabel.limit)"
        submit.isEnabled = valid && value != old
        hint.textColor = valid || value.isEmpty ? .secondaryLabelColor : .systemRed
        if valid || value.isEmpty || units.count > VolumeLabel.limit {
            hint.stringValue = count + "  ·  " + language(.labelLimit)
        } else if let first = units.first, let last = units.last,
                  [32, 45, 46].contains(first) || [32, 46].contains(last) {
            hint.stringValue = language(.labelEdges)
        } else {
            hint.stringValue = language(.labelCharacters) + "  /  \\  :  ,  *  ?  \"  <  >  |"
        }
        field.setAccessibilityHelp(hint.stringValue)
    }
    static func ask(_ volume: TrayVolume, _ old: String, _ language: AppLanguage) -> String? {
        let prompt = RenamePanel(volume, old, language)
        NSApp.activate()
        guard prompt.box.runModal() == .alertFirstButtonReturn, prompt.submit.isEnabled else { return nil }
        return prompt.field.stringValue
    }
}
