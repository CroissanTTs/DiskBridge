// Exercise the native copy and save APIs on a pre-validated disk image only.
import Foundation
import Darwin

enum Check: Error { case identity, mismatch, invisible }

@main struct FileManagerLab {
    static func main(){
        do {try exercise()} catch {
            FileHandle.standardError.write(Data(("Native file operation failed \(error)\n").utf8))
            exit(1)
        }
    }

    static func exercise() throws {
        let args = CommandLine.arguments
        let fm = FileManager.default
        guard args.count == 5, getuid() != 0,
              args[1].range(of: #"^/Volumes/DBF[0-9A-F]{8}\z"#, options: .regularExpression) != nil,
              let expectedDevice = Int32(args[3]),
              let expectedInode = UInt64(args[4]) else { throw Check.identity }
        let root = URL(fileURLWithPath: args[1], isDirectory: true)
        let work = URL(fileURLWithPath: args[2], isDirectory: true)
        let cwd = URL(fileURLWithPath: fm.currentDirectoryPath).appendingPathComponent(".runtime/driver")
        guard root.resolvingSymlinksInPath().path == root.path, work.resolvingSymlinksInPath().path == work.path,
              work.lastPathComponent.hasPrefix("finder-lab-"), work.deletingLastPathComponent().path == cwd.path
        else { throw Check.identity }
        let fd = open(root.path, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC)
        guard fd >= 0 else { throw Check.identity }
        defer { close(fd) }
        func confirm() throws {
            var mounted = stat(), held = stat(), fs = statfs()
            guard lstat(root.path, &mounted) == 0, fstat(fd, &held) == 0, fstatfs(fd, &fs) == 0,
                  mounted.st_dev == held.st_dev, held.st_dev == expectedDevice,
                  mounted.st_ino == held.st_ino, held.st_ino == expectedInode,
                  withUnsafeBytes(of: fs.f_fstypename, { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }) == "diskbridgentfs"
            else { throw Check.identity }
        }
        try confirm()
        // A successful automount can arrive before Foundation refreshes its
        // volume list. Require the complete set of checks on the same device.
        for attempt in 0...25 {
            try confirm()
            let fresh=URL(fileURLWithPath: root.path,isDirectory:true)
            let attrs=try fresh.resourceValues(forKeys:[.isVolumeKey,.volumeIsBrowsableKey,.volumeIsLocalKey,.volumeIsReadOnlyKey,.volumeNameKey])
            let visible = fm.mountedVolumeURLs(includingResourceValuesForKeys:nil,options:[.skipHiddenVolumes])?.contains{$0.path==root.path}==true
            if attrs.isVolume==true && attrs.volumeIsBrowsable==true && attrs.volumeIsReadOnly==false &&
                   attrs.volumeIsLocal==true && attrs.volumeName==root.lastPathComponent && visible { break }
            if attempt==25 {
                print("Visible",visible,"volume",attrs.isVolume as Any,"browsable",attrs.volumeIsBrowsable as Any,
                      "read-only",attrs.volumeIsReadOnly as Any,"local",attrs.volumeIsLocal as Any,
                      "name",attrs.volumeName as Any,"expected",root.lastPathComponent)
                throw Check.invisible
            }
            Thread.sleep(forTimeInterval:0.1)
        }
        print("PASS FileManager sees the local volume as browsable, visible and writable")
        let source = work.appendingPathComponent("原始样本.txt")
        let output = work.appendingPathComponent("back/返回样本.txt")
        let folder = root.appendingPathComponent("移入测试", isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: false)
        let initial = folder.appendingPathComponent("原始样本.txt")
        let renamed = folder.appendingPathComponent("返回样本.txt")
        try confirm()
        try fm.copyItem(at: source, to: initial)
        try fm.moveItem(at: initial, to: renamed)
        try fm.copyItem(at: renamed, to: output)
        let data = try Data(contentsOf: source)
        guard !fm.fileExists(atPath: initial.path), try Data(contentsOf: output) == data,
              try Data(contentsOf: renamed) == data else { throw Check.mismatch }
        try confirm()
        try (Data("swift-save\n".utf8) + data).write(to: renamed, options: [.atomic])
        guard try Data(contentsOf: renamed) == Data("swift-save\n".utf8) + data else { throw Check.mismatch }
        try confirm()
        print("PASS Swift FileManager.copyItem, moveItem, readback and atomic Data.write")
    }
}
