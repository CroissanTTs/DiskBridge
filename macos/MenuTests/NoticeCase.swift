// SPDX-License-Identifier: MIT
import Foundation

func noticeCase()throws {
    let fm=FileManager.default
    let root=fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try fm.createDirectory(at:root,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
    defer {try? fm.removeItem(at:root)}
    let fd=open(root.path,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC)
    precondition(fd>=0)
    defer {close(fd)}
    let folder=root.appendingPathComponent(".fseventsd")
    let note=folder.appendingPathComponent(EventsNotice.file)
    let marker=folder.appendingPathComponent("fseventsd-uuid")
    let unrelated=root.appendingPathComponent("User")
    try fm.createDirectory(at:unrelated,withIntermediateDirectories:false)
    let markerData=Data(UUID().uuidString.utf8)
    func install()throws->Bool { try EventsNotice.install(root:fd){} }
    func refuse() {precondition((try? install())==nil)}
    refuse()
    try fm.createSymbolicLink(at:folder,withDestinationURL:unrelated)
    refuse()
    try fm.removeItem(at:folder)
    try fm.createDirectory(at:folder,withIntermediateDirectories:false)
    refuse()
    try markerData.write(to:marker)
    try fm.createSymbolicLink(at:note,withDestinationURL:marker)
    refuse()
    try fm.removeItem(at:note)
    let old=Data("Already here".utf8)
    try old.write(to:note)
    refuse()
    var state=stat()
    precondition(lstat(folder.path,&state)==0 && state.st_flags & UInt32(UF_HIDDEN)==0)
    precondition((try? Data(contentsOf:note))==old)
    try fm.removeItem(at:note)
    let expired=try? EventsNotice.install(root:fd){throw posix(ESTALE)}
    precondition(expired==nil && !fm.fileExists(atPath:note.path))
    let first=try install()
    let again=try install()
    precondition(first && !again)
    precondition(lstat(folder.path,&state)==0 && state.st_flags & UInt32(UF_HIDDEN) != 0)
    let text=try String(contentsOf:note,encoding:.utf8)
    precondition(text.contains("Windows") && text.contains("请勿删除") && text.contains("macOS"))
    precondition((try? Data(contentsOf:marker))==markerData)
    precondition((try? fm.contentsOfDirectory(atPath:unrelated.path))==[])
    print("Event directory scope, stale mount, symlinks, no clobber, UTF-8 notice and idempotence OK")
}
