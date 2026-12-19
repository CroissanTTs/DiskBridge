// SPDX-License-Identifier: MIT
#pragma once
#include "Policy.hpp"
#include <DiskArbitration/DiskArbitration.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOKitLib.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <array>
#include <optional>
#include <memory>
#include <utility>

namespace direct {
template<class T> struct CF {
    T value;
    explicit CF(T x):value(x){}
    CF(const CF&)=delete;
    CF& operator=(const CF&)=delete;
    ~CF(){if(value)CFRelease(value);}
    operator T()const{return value;}
};
struct IO {
    io_service_t value;
    explicit IO(io_service_t x):value(x){}
    IO(const IO&)=delete;
    IO& operator=(const IO&)=delete;
    ~IO(){if(value)IOObjectRelease(value);}
    operator io_service_t()const{return value;}
};
struct OwnedFD {
    int fd;
    explicit OwnedFD(int x=-1):fd(x){}
    OwnedFD(const OwnedFD&)=delete;
    OwnedFD& operator=(const OwnedFD&)=delete;
    OwnedFD(OwnedFD&& o) noexcept:fd(std::exchange(o.fd,-1)){}
    ~OwnedFD(){if(fd>=0)close(fd);}
};
inline bool isConsole(uid_t user){
    uid_t uid=0;
    gid_t gid=0;
    CF name(SCDynamicStoreCopyConsoleUser(nullptr,&uid,&gid));
    return name.value && user!=0 && user==uid && !CFEqual(name,CFSTR("loginwindow"));
}
inline std::string utf(CFTypeRef v){
    std::array<char,1024> buf{};
    if(!v || CFGetTypeID(v)!=CFStringGetTypeID())return {};
    auto s=static_cast<CFStringRef>(v);
    if(!CFStringGetCString(s,buf.data(),buf.size(),kCFStringEncodingUTF8))return {};
    CF check(CFStringCreateWithCString(nullptr,buf.data(),kCFStringEncodingUTF8));
    if(!check.value || !CFEqual(check,s))return {};
    return buf.data();
}
inline bool equal(io_service_t item,CFStringRef key,CFTypeRef val){
    CF found(IORegistryEntryCreateCFProperty(item,key,nullptr,0));
    return found.value && CFEqual(found,val);
}
inline uint64_t attribute(io_service_t item,CFStringRef key){
    CF found(IORegistryEntryCreateCFProperty(item,key,nullptr,0));
    int64_t v=0;
    if(!found.value || CFGetTypeID(found)!=CFNumberGetTypeID() ||
       !CFNumberGetValue(static_cast<CFNumberRef>(found.value),kCFNumberSInt64Type,&v) || v<=0)return 0;
    return uint64_t(v);
}
inline std::optional<MediaID> inspect(const std::string& bsd) {
    if(!partition(bsd))return {};
    CF session(DASessionCreate(nullptr));
    if(!session.value)return {};
    CF child(DADiskCreateFromBSDName(nullptr,session,bsd.c_str()));
    if(!child.value || !DADiskGetBSDName(child) || bsd!=DADiskGetBSDName(child))return {};
    CF whole(DADiskCopyWholeDisk(child));
    if(!whole.value || !DADiskGetBSDName(whole))return {};
    MediaID id{bsd,DADiskGetBSDName(whole)};
    IO leaf(DADiskCopyIOMedia(child)),parent(DADiskCopyIOMedia(whole));
    if(!leaf.value || !parent.value || !IOObjectConformsTo(leaf,"IOMedia") ||
       !IOObjectConformsTo(parent,"IOMedia") || IORegistryEntryGetRegistryEntryID(leaf,&id.media) ||
       IORegistryEntryGetRegistryEntryID(parent,&id.parent))return {};
    CF desc(DADiskCopyDescription(whole));
    if(!desc.value || CFDictionaryGetValue(desc,kDADiskDescriptionDeviceInternalKey)!=kCFBooleanFalse ||
       !equal(leaf,CFSTR("Whole"),kCFBooleanFalse) || !equal(leaf,CFSTR("Leaf"),kCFBooleanTrue) ||
       !equal(parent,CFSTR("Whole"),kCFBooleanTrue) || !equal(leaf,CFSTR("Writable"),kCFBooleanTrue) ||
       !equal(parent,CFSTR("Writable"),kCFBooleanTrue))return {};
    CF content(IORegistryEntryCreateCFProperty(leaf,CFSTR("Content"),nullptr,0));
    CF table(IORegistryEntryCreateCFProperty(parent,CFSTR("Content"),nullptr,0));
    auto scheme=utf(table);
    if(!allowedContent(utf(content)) || (scheme!="GUID_partition_scheme" && scheme!="FDisk_partition_scheme"))
        return {};
    CF bus(IORegistryEntrySearchCFProperty(leaf,kIOServicePlane,CFSTR("Protocol Characteristics"),
                                         nullptr,kIORegistryIterateRecursively|kIORegistryIterateParents));
    if(!bus.value || CFGetTypeID(bus)!=CFDictionaryGetTypeID())return {};
    auto info=static_cast<CFDictionaryRef>(bus.value);
    if(!external(utf(CFDictionaryGetValue(info,CFSTR("Physical Interconnect Location"))),
                 utf(CFDictionaryGetValue(info,CFSTR("Physical Interconnect")))))return {};
    id.bytes=attribute(leaf,CFSTR("Size"));
    id.offset=attribute(leaf,CFSTR("Base"));
    id.sector=attribute(leaf,CFSTR("Preferred Block Size"));
    struct stat st{};
    if(lstat(("/dev/r"+bsd).c_str(),&st) || !S_ISCHR(st.st_mode) || st.st_uid!=0)return {};
    id.raw=uint32_t(st.st_rdev);
    const auto capacity=attribute(parent,CFSTR("Size"));
    if(!id.coherent() || id.offset+id.bytes>capacity ||
        attribute(leaf,CFSTR("BSD Minor"))!=uint32_t(minor(st.st_rdev)))return {};
    return id;
}
struct Location {
    Use use=Use::unknown;
    std::string path;
};
inline Location mountOf(const MediaID& id) {
    if(!id.coherent())return {};
    struct statfs* list=nullptr;
    int n=getmntinfo_r_np(&list,MNT_NOWAIT);
    std::unique_ptr<struct statfs,decltype(&free)> hold(list,free);
    if(n<=0 || !list)return {};
    Location result{Use::unmounted,{}};
    const auto target="/dev/"+id.child;
    for(int i=0;i<n;++i) {
        auto& m=list[i];
        if(m.f_mntfromname!=target)continue;
        if(result.use!=Use::unmounted)return {Use::other,{}};
        result.path=m.f_mntonname;
        result.use=Use::other;
        if(string_view(m.f_fstypename)=="ntfs" && (m.f_flags&MNT_RDONLY) && (m.f_flags&MNT_LOCAL) &&
           result.path.starts_with("/Volumes/") && volumeName(string_view(result.path).substr(9)))
            result.use=Use::nativeReadOnly;
    }
    return result;
}
inline bool descriptor(int fd,const MediaID& id,Access mode) {
    struct stat st{};
    uint32_t sector=0,writable=0;
    uint64_t blocks=0;
    int flags=fcntl(fd,F_GETFL);
    return id.coherent() && flags>=0 && (flags&O_ACCMODE)==(mode==Access::write?O_RDWR:O_RDONLY) &&
           !fstat(fd,&st) && S_ISCHR(st.st_mode) && st.st_uid==0 && uint32_t(st.st_rdev)==id.raw &&
           !ioctl(fd,DKIOCGETBLOCKSIZE,&sector) && sector==id.sector &&
           !ioctl(fd,DKIOCGETBLOCKCOUNT,&blocks) && blocks==id.bytes/sector &&
           (mode==Access::inspect || (!ioctl(fd,DKIOCISWRITABLE,&writable) && writable==1));
}
}
