import AppKit
import CryptoKit
import Darwin
// SPDX-License-Identifier: MIT
// Built only for the disposable test. No signing identity, entitlements, or device APIs.
import Foundation

enum Problem: Error {
  case wrongTarget, cancelled, badData, stalled
  case io(String, Int32)
}
func ok(_ condition: Bool, _ operation: String) throws {
  if !condition { throw Problem.io(operation, errno) }
}
func checksum(_ a: Data) -> String {
  SHA256.hash(data: a).map { String(format: "%02x", $0) }.joined()
}
func string<T>(_ item: T) -> String {
  withUnsafeBytes(of: item) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
}
func now() -> Double { Double(DispatchTime.now().uptimeNanoseconds) * 1e-9 }
func generate(_ data: inout Data, seed: UInt64) {
  data.withUnsafeMutableBytes { raw in
    let b = raw.bindMemory(to: UInt64.self)
    var s = seed
    for j in 0..<b.count {
      s &+= 0x9e37_79b9_7f4a_7c15
      var v = s
      v = (v ^ (v >> 30)) &* 0xbf58_476d_1ce4_e5b9
      v = (v ^ (v >> 27)) &* 0x94d0_49bb_1331_11eb
      b[j] = v ^ (v >> 31)
    }
  }
}
func canonical(_ path: String) -> String? {
  guard let c = realpath(path, nil) else { return nil }
  defer { free(c) }
  return String(cString: c)
}
func regular(_ fd: Int32, on dev: Int32, length: Int) -> UInt64? {
  var item = stat()
  guard fstat(fd, &item) == 0, (item.st_mode & S_IFMT) == S_IFREG, item.st_dev == dev,
    item.st_size == length, item.st_nlink == 1
  else { return nil }
  return item.st_ino
}
func flag(_ fd: Int32, _ cmd: Int32) -> Int32 { fcntl(fd, cmd, 1) == 0 ? 0 : errno }
let MiB = 1 << 20
let patch = Data("DiskBridge · 局部写回成功".utf8)
let text = Data("工程文稿 ✅\n第二版\n".utf8)

struct Trial {
  let root: URL
  let dev: Int32
  let inode: UInt64
  let logfd: Int32
  let pilot: Bool
  let externalImage: Bool
  func log(_ d: [String: Any]) {
    if var buf = try? JSONSerialization.data(withJSONObject: d, options: [.sortedKeys]) {
      buf.append(10)
      buf.withUnsafeBytes { b in _ = write(logfd, b.baseAddress!, b.count) }
    }
  }
  func verify(_ fd: Int32) throws {
    var f = statfs()
    var s = stat()
    var t = stat()
    guard lstat(root.path, &s) == 0, fstat(fd, &t) == 0, s.st_dev == dev, t.st_dev == dev,
      s.st_ino == inode, t.st_ino == inode,
      fstatfs(fd, &f) == 0, (f.f_flags & UInt32(MNT_RDONLY)) == 0
    else { throw Problem.wrongTarget }
    guard string(f.f_fstypename) == "nfs", string(f.f_mntfromname).hasSuffix(":/DBProof"),
      string(f.f_mntonname) == root.path
    else { throw Problem.wrongTarget }
  }
  func small(_ fd: Int32) throws {
    let fm = FileManager.default
    let old = root.appendingPathComponent("old.bin")
    var contents = try Data(contentsOf: old)
    guard checksum(contents) == "1e2aa5ffba8a5a065aee0cfe92c4f8241c640c89fb17068d6241113b895300bc"
    else { throw Problem.badData }
    try verify(fd)
    let f = openat(fd, "old.bin", O_RDWR | O_CLOEXEC | O_NOFOLLOW)
    try ok(f >= 0, "open existing file")
    do {
      defer { close(f) }
      guard let id = regular(f, on: dev, length: 65539) else { throw Problem.wrongTarget }
      try patch.withUnsafeBytes { buf in
        try ok(pwrite(f, buf.baseAddress!, buf.count, 4093) == buf.count, "patch")
      }
      try ok(fsync(f) == 0, "patch fsync")
      guard regular(f, on: dev, length: 65539) == id else { throw Problem.badData }
      contents.replaceSubrange(4093..<(4093 + patch.count), with: patch)
    }
    guard try Data(contentsOf: old) == contents else { throw Problem.badData }
    log(["ok": "original file modified across a 4 KiB boundary", "sha256": checksum(contents)])
    let folder = root.appendingPathComponent("工程", isDirectory: true)
    try verify(fd)
    try fm.createDirectory(at: folder, withIntermediateDirectories: false)
    let stage = folder.appendingPathComponent("暂存.txt")
    let doc = folder.appendingPathComponent("文稿.txt")
    try Data("version one".utf8).write(to: stage, options: .withoutOverwriting)
    try fm.moveItem(at: stage, to: doc)
    do {
      try text.write(to: doc, options: .atomic)
      guard try Data(contentsOf: doc) == text else { throw Problem.badData }
      log(["ok": "Foundation atomic save", "sha256": checksum(text)])
    } catch {
      log([
        "failed": "Foundation atomic save", "code": (error as NSError).code,
        "domain": (error as NSError).domain,
      ])
    }
    try verify(fd)
    do {
      let temp = folder.appendingPathComponent("pending")
      let replacement = folder.appendingPathComponent("target")
      try Data("before".utf8).write(to: replacement, options: .withoutOverwriting)
      try text.write(to: temp, options: .withoutOverwriting)
      try ok(rename(temp.path, replacement.path) == 0, "replace")
      guard try Data(contentsOf: replacement) == text else { throw Problem.badData }
      log(["ok": "POSIX rename replacement"])
      try fm.removeItem(at: replacement)
      guard !(try fm.contentsOfDirectory(atPath: folder.path)).contains("target") else {
        throw Problem.badData
      }
      log(["ok": "enumeration and remove"])
    } catch { log(["failed": "rename/unlink", "error": String(describing: error)]) }
    do {
      let a = openat(fd, "old.bin", O_RDWR | O_NOFOLLOW)
      let b = openat(fd, "old.bin", O_RDWR | O_NOFOLLOW)
      defer {
        if a >= 0 { close(a) }
        if b >= 0 { close(b) }
      }
      if a >= 0, b >= 0, flock(a, LOCK_EX | LOCK_NB) == 0, flock(b, LOCK_EX | LOCK_NB) < 0,
        errno == EWOULDBLOCK,
        flock(a, LOCK_UN) == 0, flock(b, LOCK_EX | LOCK_NB) == 0
      {
        log(["ok": "second open excluded by local flock"])
      } else {
        log(["failed": "local flock", "errno": errno])
      }
    }
  }
  func stream(_ dir: Int32, _ mb: Int, profile: UInt8, probe: Bool = false) throws -> Double {
    let n = mb * MiB
    var data = Data(count: n)
    var fileID: UInt64?
    // Keep a single inode for creation and all three full-file overwrites.
    // Retain the last version for independent offline NTFS verification.
    let name = probe ? "pilot-\(profile)" : "trial-\(mb)"
    var slowest = Double.greatestFiniteMagnitude
    for phase in 0...(probe ? 2 : 3) {
      let trial = max(phase, 1)
      try verify(dir)
      generate(&data, seed: UInt64((phase == 0 ? 2 : 2 * phase + 1) + mb * 256))
      let digest = checksum(data)
      let f = openat(
        dir, name, O_CLOEXEC | O_NOFOLLOW | O_RDWR | (phase == 0 ? O_CREAT | O_EXCL : 0), 0o600)
      try ok(f >= 0, "open for write")
      var row: [String: Any] = [
        "operation": phase == 0 ? "new" : "overwrite", "MiB": mb, "trial": trial, "sha256": digest,
        "profile": profile, "pilot": probe,
      ]
      do {
        var open = true
        defer { if open { close(f) } }
        guard let id = regular(f, on: dev, length: phase == 0 ? 0 : n),
          fileID == nil || fileID == id
        else { throw Problem.wrongTarget }
        fileID = id
        try ok(fcntl(f, F_NOCACHE, 1) == 0, "write F_NOCACHE")
        row["writeNoCache"] = 0
        var worst: UInt64 = 0
        let start = DispatchTime.now().uptimeNanoseconds
        try data.withUnsafeBytes { b in
          for k in stride(from: 0, to: n, by: 4 * MiB) {
            let len = min(n - k, 4 * MiB)
            let before = DispatchTime.now().uptimeNanoseconds
            try ok(pwrite(f, b.baseAddress! + k, len, off_t(k)) == len, "pwrite")
            worst = max(worst, DispatchTime.now().uptimeNanoseconds - before)
            if worst > 5_000_000_000 {
              try ok(fsync(f) == 0, "sync before stopping")
              log([
                "stalledAt": k, "delayNs": worst, "MiB": mb, "trial": trial, "profile": profile,
                "pilot": probe,
              ])
              throw Problem.stalled
            }
          }
        }
        try ok(fsync(f) == 0, "fsync")
        try ok(fcntl(f, F_FULLFSYNC, 1) == 0, "F_FULLFSYNC")
        let err = close(f)
        open = false
        try ok(err == 0, "close written")
        let end = DispatchTime.now().uptimeNanoseconds
        let seconds = Double(end - start) * 1e-9
        row["maxPwriteMs"] = Double(worst) / 1e6
        row["writeStart"] = start
        row["writeEnd"] = end
        row["writeSec"] = seconds
        row["writeMBs"] = Double(n) / 1e6 / seconds
        row["fullSync"] = 0
        if phase > 0 { slowest = min(slowest, Double(n) / 1e6 / seconds) }
        row["inode"] = id
      }
      data.resetBytes(in: 0..<n)
      try verify(dir)
      let r = openat(dir, name, O_CLOEXEC | O_NOFOLLOW | O_RDONLY)
      try ok(r >= 0, "open for read")
      do {
        var open = true
        defer { if open { close(r) } }
        guard regular(r, on: dev, length: n) == fileID else { throw Problem.wrongTarget }
        try ok(fcntl(r, F_NOCACHE, 1) == 0, "read F_NOCACHE")
        row["readNoCache"] = 0
        let t = now()
        try data.withUnsafeMutableBytes { b in
          for k in stride(from: 0, to: n, by: 4 * MiB) {
            let len = min(n - k, 4 * MiB)
            try ok(pread(r, b.baseAddress! + k, len, off_t(k)) == len, "pread")
          }
        }
        let err = close(r)
        open = false
        try ok(err == 0, "close read")
        let seconds = now() - t
        row["readSec"] = seconds
        row["readMBs"] = Double(n) / 1e6 / seconds
      }
      guard checksum(data) == digest else { throw Problem.badData }
      row["verified"] = true
      row["sameFile"] = true
      log(row)
    }
    if probe {
      try verify(dir)
      try ok(unlinkat(dir, name, 0) == 0, "unlink pilot")
    }
    return slowest
  }

  // Pilot files are independent of the held-out measurements. Set the
  // bounded scheduling policy only when no file operation is in flight.
  func choose(_ dir: Int32) throws -> UInt8 {
    if !pilot { return 10 }
    let path = root.deletingLastPathComponent().appendingPathComponent("tuning")
    let f = open(path.path, O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_RDWR)
    try ok(f >= 0, "open pilot control")
    defer { close(f) }
    var s = stat()
    guard fstat(f, &s) == 0, (s.st_mode & S_IFMT) == S_IFREG, s.st_uid == getuid(), s.st_nlink == 1,
      s.st_size == 1, s.st_dev != dev, (s.st_mode & 0o077) == 0
    else { throw Problem.wrongTarget }
    func select(_ value: UInt8) throws {
      var value = value
      try ok(pwrite(f, &value, 1, 0) == 1, "select pilot")
    }
    var winner: UInt8 = 0
    var highest: Double = 0
    var stalls = 0
    for value: UInt8 in [1, 0, 2, 4, 3, 5, 10] {
      try select(value)
      do {
        let score = try autoreleasepool { try stream(dir, 384, profile: value, probe: true) }
        if score > highest {
          winner = value
          highest = score
        }
      } catch Problem.stalled {
        stalls += 1
        if stalls >= 2 { break }
      }
    }
    guard highest > 0 else { throw Problem.stalled }
    try select(winner)
    log(["ok": "pilot completed", "winner": winner, "minimumRate": highest])
    return winner
  }
  func failedCommit(_ dir: Int32) throws {
    try verify(dir)
    let fd = openat(dir, "old.bin", O_CLOEXEC | O_NOFOLLOW | O_RDWR)
    try ok(fd >= 0, "open failure probe")
    guard regular(fd, on: dev, length: 65539) != nil else {
      close(fd)
      throw Problem.wrongTarget
    }
    let message = Data("DBProof-synthetic-sync-failure-end".utf8)
    let n = message.withUnsafeBytes { pwrite(fd, $0.baseAddress!, message.count, 16384) }
    let writeError: Int32 = n == message.count ? 0 : errno
    let syncError: Int32 = fsync(fd) == 0 ? 0 : errno
    let fullError = flag(fd, F_FULLFSYNC)
    let closeError: Int32 = close(fd) == 0 ? 0 : errno
    log([
      "fault": "synthetic commit at last edit", "written": n, "writeError": writeError,
      "fsyncError": syncError, "fullSyncError": fullError, "closeError": closeError,
    ])
  }
  func exercise() throws {
    let fd = open(root.path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
    try ok(fd >= 0, "open test directory")
    defer { close(fd) }
    try verify(fd)
    log(["ok": "mount identity verified"])
    try small(fd)
    let profile = try choose(fd)
    for size in externalImage ? [256] : [1024, 2048, 3800] {
      _ = try autoreleasepool { try stream(fd, size, profile: profile) }
    }
    try failedCommit(fd)
    log(["ok": "end"])
  }
}
@main struct App {
  @MainActor static func main() {
    let a = CommandLine.arguments
    let pilot = a.count == 6 && a[5] == "pilot"
    let externalImage = a.count == 6 && a[5] == "external-image"
    guard a.count == 5 || pilot || externalImage else { exit(1) }
    guard geteuid() == getuid(), getuid() != 0,
      a[1].range(of: #"^/private/tmp/db-ntproof-[a-z0-9_]{8}\z"#, options: .regularExpression)
        != nil,
      let dev = Int32(a[3]), let inode = UInt64(a[4])
    else { exit(1) }
    let base = URL(fileURLWithPath: a[1], isDirectory: true)
    var owner = stat()
    guard canonical(a[1]) == a[1], lstat(a[1], &owner) == 0, owner.st_uid == getuid(),
      (owner.st_mode & 0o077) == 0,
      (owner.st_mode & S_IFMT) == S_IFDIR
    else { exit(1) }
    let logfd = open(
      base.appendingPathComponent("result.jsonl").path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
      0o600)
    guard logfd >= 0 else { exit(1) }
    let u = URL(fileURLWithPath: a[2], isDirectory: true)
    let trial = Trial(root: u, dev: dev, inode: inode, logfd: logfd, pilot: pilot, externalImage: externalImage)
    defer { close(logfd) }
    do {
      guard u.path == base.appendingPathComponent("Test").path else { throw Problem.wrongTarget }
      let app = NSApplication.shared
      app.setActivationPolicy(.regular)
      app.activate(ignoringOtherApps: true)
      let dialog = NSOpenPanel()
      dialog.canChooseDirectories = true
      dialog.canChooseFiles = false
      dialog.allowsMultipleSelection = false
      dialog.canCreateDirectories = false
      dialog.title = "盘桥 · 安全覆写验证"
      dialog.message = externalImage
        ? "只选择本次 Test。在外接 Data 的临时镜像内验证 256 MiB 覆写、文稿保存和失败报错，不格式化硬盘。"
        : "只选择本次 Test。将在本机临时镜像内执行多轮覆写和读回，最后模拟一次同步失败。不会写外接盘。"
      dialog.prompt = "验证此测试目录"
      dialog.directoryURL = u
      dialog.showsHiddenFiles = false
      // Leave no temporary mount waiting indefinitely for a directory choice.
      let timeout = Timer(timeInterval: 900, repeats: false) { _ in
        MainActor.assumeIsolated {
          if let panel = NSApplication.shared.modalWindow as? NSOpenPanel { panel.cancel(nil) }
        }
      }
      RunLoop.main.add(timeout, forMode: .modalPanel)
      let answer = dialog.runModal()
      timeout.invalidate()
      guard answer == .OK, let url = dialog.url else { throw Problem.cancelled }
      let access = url.startAccessingSecurityScopedResource()
      defer { if access { url.stopAccessingSecurityScopedResource() } }
      guard canonical(url.path) == u.path else { throw Problem.wrongTarget }
      trial.log(["ok": "selected exact test directory"])
      let activity = ProcessInfo.processInfo.beginActivity(
        options: .userInitiated, reason: "用户选择的本机镜像覆写与同步验证")
      defer { ProcessInfo.processInfo.endActivity(activity) }
      app.hide(nil)
      let task = DispatchGroup()
      task.enter()
      DispatchQueue.global(qos: .userInitiated).async {
        defer { task.leave() }
        do { try trial.exercise() } catch { trial.log(["abort": String(describing: error)]) }
      }
      while task.wait(timeout: .now()) == .timedOut {
        RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.1))
      }
    } catch {
      trial.log(["abort": String(describing: error)])
      exit(2)
    }
  }
}
