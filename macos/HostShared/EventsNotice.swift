// SPDX-License-Identifier: MIT
import Foundation
import Darwin

// An explicit, per-mount action. Never create the system directory, change
// its event history, disable logging, or overwrite an existing notice.
enum EventsNotice {
    static let file="README-请勿删除.txt"
    static let bytes=Data(("\u{FEFF}"+"""
    请勿删除、移动或重命名此文件夹

    .fseventsd 是 macOS 用来记录本卷文件变化的系统目录。它不存放文件备份。
    日常操作请返回硬盘根目录，在自己的文件夹里打开和保存文档。
    请保留目录中的系统文件，不要编辑或清空它们。删除历史记录可能让应用重新扫描硬盘。
    Windows 开启“显示隐藏的项目”时仍能看见这个目录。关闭该选项可将它隐藏。
    跨电脑使用前，请保存并关闭文件，安全弹出硬盘后再拔线。

    Please leave this folder in place.
    macOS uses .fseventsd to track file changes on this volume. This is not a backup.
    Keep the system files intact. Open and save documents in your own folders.
    In Windows, turn off "Hidden items" in File Explorer to hide this directory.
    Save and close files, then safely eject the drive before disconnecting it.

    说明由盘桥添加 / Notice added by DiskBridge
    """).replacingOccurrences(of:"\n",with:"\r\n").utf8)+Data([13,10])

    private static func info(_ fd:Int32)throws -> stat {
        var s=stat()
        guard fstat(fd,&s)==0 else {throw posix(errno)}
        return s
    }
    private static func entry(_ dir:Int32,_ name:String)throws -> stat {
        var s=stat()
        guard fstatat(dir,name,&s,AT_SYMLINK_NOFOLLOW)==0 else {throw posix(errno)}
        return s
    }
    private static func same(_ a:stat,_ b:stat) -> Bool {
        a.st_dev==b.st_dev && a.st_ino==b.st_ino && (a.st_mode&S_IFMT)==(b.st_mode&S_IFMT)
    }
    static func install(root:Int32,validate:()throws->Void)throws -> Bool {
        try validate()
        let parent=try info(root)
        let dir=openat(root,".fseventsd",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW)
        guard dir>=0 else { throw posix(errno) }
        defer {close(dir)}
        let folder=try info(dir)
        try requireValid(folder.st_dev==parent.st_dev && folder.st_ino != parent.st_ino,ESTALE)
        let marker=try entry(dir,"fseventsd-uuid")
        try requireValid(marker.st_dev==parent.st_dev && marker.st_mode&S_IFMT==S_IFREG &&
            marker.st_nlink==1 && (36...37).contains(marker.st_size),EINVAL)
        func anchored()throws {
            try validate()
            try requireValid(same(folder,try entry(root,".fseventsd")) &&
                same(marker,try entry(dir,"fseventsd-uuid")),ESTALE)
        }
        try anchored()
        let flags=O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK
        var note=openat(dir,file,O_CREAT|O_EXCL|O_RDWR|flags,0o644)
        let created=note>=0
        if !created {
            guard errno==EEXIST else {throw posix(errno)}
            let existing=try entry(dir,file)
            try requireValid(existing.st_mode&S_IFMT==S_IFREG && existing.st_nlink==1 &&
                existing.st_dev==folder.st_dev && existing.st_size==bytes.count,EEXIST)
            note=openat(dir,file,O_RDONLY|flags)
            guard note>=0 else {throw posix(errno)}
        }
        defer {close(note)}
        let original=try info(note)
        try requireValid(original.st_mode&S_IFMT==S_IFREG && original.st_dev==folder.st_dev &&
            original.st_nlink==1 && same(original,try entry(dir,file)),ESTALE)
        if created {
            try bytes.withUnsafeBytes { buffer in
                var pos=0
                while pos<buffer.count {
                    let n=Darwin.write(note,buffer.baseAddress!.advanced(by:pos),buffer.count-pos)
                    if n<0 && errno==EINTR{continue}
                    guard n>0 else{throw posix(n<0 ? errno:EIO)}
                    pos+=n
                }
            }
            guard fsync(note)==0 else{throw posix(errno)}
        }
        var got=Data(count:bytes.count+1)
        let count=got.withUnsafeMutableBytes {pread(note,$0.baseAddress,$0.count,0)}
        guard count>=0 else{throw posix(errno)}
        got.count=count
        try requireValid(got==bytes,created ? EIO:EEXIST)
        try anchored()
        try requireValid(same(original,try entry(dir,file)) && (try info(note)).st_size==bytes.count,ESTALE)
        let old=try info(dir).st_flags
        if old & UInt32(UF_HIDDEN)==0 {
            guard fchflags(dir,old|UInt32(UF_HIDDEN))==0 else {throw posix(errno)}
            guard fsync(dir)==0 else {throw posix(errno)}
        }
        try anchored()
        try requireValid(try info(dir).st_flags & UInt32(UF_HIDDEN) != 0,EIO)
        return created
    }
}
