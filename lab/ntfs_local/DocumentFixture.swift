// SPDX-License-Identifier: MIT
// Local document-framework fixture for appledouble_document.py. No interactive UI.
import AppKit
import CoreText
import Darwin
import PDFKit

private enum FixtureError: Error {
    case directory, rendering, attribute(String), version(Int)
}

private final class FixtureDocument: NSDocument {
    override class var preservesVersions: Bool { false }
    override var keepBackupFile: Bool { false }
    nonisolated(unsafe) var payload = Data()

    override func read(from data: Data, ofType type: String) throws {
        payload = data
    }

    override func data(ofType type: String) throws -> Data {
        payload
    }
}

@main
private struct DocumentFixture {
    static func pageData() throws -> Data {
        let buffer = NSMutableData()
        var box = CGRect(x: 0, y: 0, width: 420, height: 210)
        guard let consumer = CGDataConsumer(data: buffer),
              let context = CGContext(consumer: consumer, mediaBox: &box, nil)
        else { throw FixtureError.rendering }
        context.beginPDFPage(nil)
        context.textPosition = CGPoint(x: 32, y: 149)
        let font = CTFontCreateWithName("Helvetica" as CFString, 20, nil)
        let text = NSAttributedString(string: "Disk Bridge PDF save test", attributes: [.font: font])
        CTLineDraw(CTLineCreateWithAttributedString(text), context)
        context.endPDFPage()
        context.closePDF()
        return buffer as Data
    }

    static func attribute(_ key: String, _ data: Data, on url: URL) throws {
        let code = data.withUnsafeBytes {
            setxattr(url.path, key, $0.baseAddress, data.count, 0, XATTR_CREATE)
        }
        guard code == 0 else { throw FixtureError.attribute(key) }
    }

    @MainActor static func main() {
        do {
            try generate()
        } catch {
            FileHandle.standardError.write(Data("Document fixture failed: \(error)\n".utf8))
            exit(1)
        }
    }

    @MainActor static func generate() throws {
        let files = FileManager.default
        let root = URL(fileURLWithPath: files.currentDirectoryPath, isDirectory: true)
        var info = stat()
        guard CommandLine.arguments.count == 1, getuid() == geteuid(), getuid() != 0,
              root.deletingLastPathComponent().path == "/private/tmp",
              root.lastPathComponent.hasPrefix("db-ntproof-"), lstat(".", &info) == 0,
              info.st_uid == getuid(), info.st_mode & 0o077 == 0,
              try files.contentsOfDirectory(atPath: root.path) == ["document-fixture"]
        else { throw FixtureError.directory }
        let app = NSApplication.shared
        app.setActivationPolicy(.prohibited)
        app.finishLaunching()
        let versions = root.appendingPathComponent("Versions", isDirectory: true)
        try files.createDirectory(at: versions, withIntermediateDirectories: false)
        let url = versions.appendingPathComponent("Document.pdf")
        var expected = try pageData()
        try expected.write(to: url, options: .withoutOverwriting)
        let tag = try PropertyListSerialization.data(fromPropertyList: ["文件标签\n4"],
                                                    format: .binary, options: 0)
        try attribute("com.apple.metadata:_kMDItemUserTags", tag, on: url)
        try attribute("org.diskbridge.testnote", Data("test note".utf8), on: url)

        let kinds: [PDFAnnotationSubtype] = [.circle, .square]
        for n in 0...kinds.count {
            let current = try Data(contentsOf: url)
            guard current == expected, let pdf = PDFDocument(data: current), let page = pdf.page(at: 0),
                  page.string?.contains("Disk Bridge PDF save test") == true,
                  page.annotations.count == n,
                  page.annotations.compactMap(\.type).sorted() == Array(["Circle", "Square"].prefix(n))
            else { throw FixtureError.version(n) }
            try files.copyItem(at: url, to: versions.appendingPathComponent("\(n).pdf"))
            print("PDFKit verified revision", n, "annotations", n)
            if n == kinds.count { break }
            let bounds = CGRect(x: 32 + 120 * n, y: 40, width: 92, height: 64)
            let note = PDFAnnotation(bounds: bounds, forType: kinds[n], withProperties: nil)
            note.color = .systemBlue
            page.addAnnotation(note)
            guard let revised = pdf.dataRepresentation() else { throw FixtureError.rendering }
            let document = try FixtureDocument(contentsOf: url, ofType: "com.adobe.pdf")
            defer { document.close() }
            guard document.payload == current else { throw FixtureError.version(n) }
            document.payload = revised
            try document.writeSafely(to: url, ofType: "com.adobe.pdf", for: .saveOperation)
            expected = revised
        }
    }
}
