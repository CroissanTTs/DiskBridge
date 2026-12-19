// SPDX-License-Identifier: MIT
#pragma once
#include "Device.hpp"
#include "db_bridge.h"
#include "journal_limits.hpp"
#include <atomic>
#include <cerrno>
#include <cstring>
#include <pwd.h>
#include <system_error>

namespace direct {
inline void insist(bool condition,int code,const char* reason) {
    if(!condition)throw std::system_error(code?code:EIO,std::generic_category(),reason);
}
inline void success(int code,const char* reason){insist(code==0,code,reason);}
using Volume=std::unique_ptr<DBVolume,decltype(&db_drop)>;
inline Volume openVolume(const DBDevice& io,const std::string& token,const char* path){
    DBVolume* volume=nullptr;
    success(db_mount(&io,token.c_str(),path,6,&volume),"NTFS");
    return Volume(volume,db_drop);
}

struct Disc {
    int fd;
    uint64_t bytes;
    uint32_t sector;
    std::atomic<bool> admitted{},failed{},touched{};
    std::atomic<uint64_t> readBytes{},written{},barriers{};
#ifdef DISKBRIDGE_DIRECT_TRIAL
    std::atomic<uint64_t> flushNanos{};
#endif
    Disc(int f,uint64_t b,uint32_t s):fd(f),bytes(b),sector(s){
        insist(f>=0 && (sector==512 || sector==4096) && bytes && bytes<=INT64_MAX && !(bytes%sector),
               EINVAL,"geometry");
    }
    bool range(uint64_t off,size_t n) const {
        return n && n<=SSIZE_MAX && !((off|n)%sector) && off<bytes && n<=bytes-off;
    }
    int error(int e){failed=true;return e?e:EIO;}
    int sync(){
        if(!admitted)return EROFS;
        if(failed)return EIO;
#ifdef DISKBRIDGE_DIRECT_TRIAL
        const auto start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#endif
        dk_synchronize_t command{};
        int r=ioctl(fd,DKIOCSYNCHRONIZE,&command);
        if(r && errno==ENOTTY)r=ioctl(fd,DKIOCSYNCHRONIZECACHE);
        if(r)return error(errno);
#ifdef DISKBRIDGE_DIRECT_TRIAL
        flushNanos+=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-start;
#endif
        ++barriers;
        return 0;
    }
    DBDevice callbacks(bool writable){
        DBDevice d{};
        d.context=this;
        d.capacity=bytes;
        d.sector=sector;
        d.read=[](void* p,uint64_t off,uint8_t* out,size_t n){
            auto& disk=*static_cast<Disc*>(p);
            if(!out || disk.failed || !disk.range(off,n))return EIO;
            auto r=pread(disk.fd,out,n,off_t(off));
            if(r!=ssize_t(n))return disk.error(r<0?errno:EIO);
            disk.readBytes+=n;
            return 0;
        };
        if(writable) {
            d.write=[](void* p,uint64_t off,const uint8_t* data,size_t n){
                auto& disk=*static_cast<Disc*>(p);
                if(!disk.admitted)return EROFS;
                if(!data || disk.failed || !disk.range(off,n))return EIO;
                disk.touched=true;
                auto r=pwrite(disk.fd,data,n,off_t(off));
                if(r!=ssize_t(n))return disk.error(r<0?errno:EIO);
                disk.written+=n;
                return 0;
            };
            d.flush=[](void* p){return static_cast<Disc*>(p)->sync();};
        }
        return d;
    }
};
struct Proof {
    std::string token,label;
    bool recover=false;
    bool operator==(const Proof&) const = default;
};
inline Proof probe(Disc& disc,const std::string& folder) {
    insist(!disc.admitted && !disc.failed,EPERM,"preflight");
    auto ro=disc.callbacks(false);
    char key[65]{},label[1024]{};
    success(db_identify(&ro,key,sizeof key,label,sizeof label),"identity");
    const int review=db_review(&ro,key,folder.c_str());
    insist(review==ENOENT || review==0,review,"journal review");
    if(!review) {
        // The core replays an interrupted transaction only after checking
        // this device's receipts and the virtual pre-rollback filesystem.
        return {key,label,true};
    }
    auto v=openVolume(ro,key,nullptr);
    const int result=db_preflight(v.get());
    if(result){
        const std::string_view detail=db_detail(v.get());
        success(result,detail=="system volume"?"system volume":
                       detail=="possible Windows hibernation"?"hibernation":"preflight");
    }
    DBState st{};
    success(db_state(v.get(),&st),"state");
    insist(!st.started && !st.stopped && !st.recovered && !st.pending && !st.writable,EROFS,"state");
    // System and hibernation markers are audited in the shared core, both
    // here and on the immutable pre-rollback view used by db_review.
    return {key,label,false};
}
// Includes an active large-copy log, atomic rotation and its final frame.
inline bool requireSpace(uint64_t available){return available>=db::journal_limits::reserve;}
inline void checkSpace(int dir){
    struct statfs fs{};
    insist(!fstatfs(dir,&fs) && (fs.f_flags&MNT_LOCAL) && !(fs.f_flags&MNT_RDONLY) &&
           !strcmp(fs.f_fstypename,"apfs") && fs.f_bsize,ENOTSUP,"local APFS journal");
    insist(fs.f_bavail<=UINT64_MAX/fs.f_bsize && requireSpace(fs.f_bavail*uint64_t(fs.f_bsize)),
           ENOSPC,"journal space");
}
inline std::string journal(){
    passwd pw{},*user=nullptr;
    std::array<char,16384> storage{};
    insist(!getpwuid_r(getuid(),&pw,storage.data(),storage.size(),&user) && user && pw.pw_dir &&
           pw.pw_dir[0]=='/',EACCES,"home");
    std::string path=std::string(pw.pw_dir)+"/Library/Application Support";
    std::array<char,PATH_MAX> abs{};
    insist(realpath(path.c_str(),abs.data()) && path==abs.data(),EACCES,"support");
    OwnedFD home(open(path.c_str(),O_CLOEXEC|O_NOFOLLOW|O_RDONLY|O_DIRECTORY));
    struct stat st{};
    insist(home.fd>=0 && !fstat(home.fd,&st) && st.st_uid==getuid() && !(st.st_mode&0022),
           EACCES,"support owner");
    checkSpace(home.fd);
    constexpr auto name="DiskBridge Direct";
    insist(mkdirat(home.fd,name,0700)==0 || errno==EEXIST,errno,"journal directory");
    OwnedFD folder(openat(home.fd,name,O_CLOEXEC|O_NOFOLLOW|O_DIRECTORY|O_RDONLY));
    insist(folder.fd>=0 && !fstat(folder.fd,&st) && st.st_uid==getuid() && !(st.st_mode&0077),
           EACCES,"journal owner");
    checkSpace(folder.fd);
    return path+"/"+name;
}
}
