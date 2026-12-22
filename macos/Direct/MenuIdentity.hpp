// SPDX-License-Identifier: MIT
#pragma once
#include "Peer.hpp"
#include <Security/Security.h>
#include <fcntl.h>
#include <unistd.h>

namespace direct {
// The Applications copy can belong to its user. Its path alone is not
// evidence that the console user approved this build. Only a root-owned
// record and the actual *live* parent can authorize a service worker.
inline constexpr char menuSeal[]="/Library/PrivilegedHelperTools/app.diskbridge.direct.menu.cdhash";

// The running code is authenticated separately. These identities detect a
// trash, replacement or uninstall *after* approval. Never switch a mounted
// volume over to a replacement build or force-close a busy filesystem.
class InstalledCopy {
    struct Entry { const char* path; dev_t dev{}; ino_t ino{}; };
    std::array<Entry,3> files;
    bool valid=false;
public:
    InstalledCopy(const char* menu=menuBinary,const char* worker=workerBinary,const char* record=menuSeal)
        :files{{{menu},{worker},{record}}} {
        for(size_t i=0;i<files.size();++i){
            auto& entry=files[i];
            struct stat st{};
            if(!localFile(entry.path,st,i!=2))return;
            entry.dev=st.st_dev;
            entry.ino=st.st_ino;
        }
        valid=true;
    }
    bool present() const {
        if(!valid)return false;
        for(size_t i=0;i<files.size();++i){
            const auto& entry=files[i];
            struct stat st{};
            if(!localFile(entry.path,st,i!=2) || st.st_dev!=entry.dev || st.st_ino!=entry.ino)return false;
        }
        return true;
    }
};

// All transitions run on the service's main queue. A timer from a previous
// idle period must not interrupt an incoming request or an active lease.
class ServiceActivity {
    size_t count=0;
    uint64_t generation=0;
public:
    void open(){++count;++generation;}
    void close(){if(count){--count;++generation;}}
    uint64_t ticket() const{return generation;}
    bool idle(uint64_t since) const{return count==0 && since==generation;}
};
inline std::string approvedHash(const char *path,uid_t owner) {
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return {};
    struct stat st{};
    std::array<char,41> data{};
    bool ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_nlink==1 && st.st_uid==owner &&
            !(st.st_mode&06022) && st.st_size==40 && read(fd,data.data(),data.size())==40;
    close(fd);
    std::string hash(data.data(),40);
    return ok && validHash(hash)?hash:std::string{};
}

inline bool verifiedCode(pid_t pid,const std::string& hash) {
    if(pid<=1 || !validHash(hash))return false;
    const auto rule="identifier \"app.diskbridge.direct\" and cdhash H\""+hash+"\"";
    auto string=CFStringCreateWithCString(nullptr,rule.c_str(),kCFStringEncodingASCII);
    if(!string)return false;
    SecRequirementRef requirement=nullptr;
    auto result=SecRequirementCreateWithString(string,kSecCSDefaultFlags,&requirement);
    CFRelease(string);
    if(result!=errSecSuccess || !requirement)return false;
    SecCodeRef code=nullptr;
    auto value=CFNumberCreate(nullptr,kCFNumberSInt32Type,&pid);
    if(value) {
        const void *keys[]={kSecGuestAttributePid};
        const void *values[]={value};
        auto query=CFDictionaryCreate(nullptr,keys,values,1,&kCFTypeDictionaryKeyCallBacks,
                                     &kCFTypeDictionaryValueCallBacks);
        if(query) {
            result=SecCodeCopyGuestWithAttributes(nullptr,query,kSecCSDefaultFlags,&code);
            CFRelease(query);
        }
        CFRelease(value);
    }
    const bool ok=code && result==errSecSuccess &&
                  SecCodeCheckValidity(code,kSecCSStrictValidate,requirement)==errSecSuccess;
    if(code)CFRelease(code);
    CFRelease(requirement);
    return ok;
}

inline bool approvedMenu(pid_t parent) {
    if(parent!=getppid() || !installed(parent,menuBinary))return false;
    // A child is reparented to launchd if the original menu exited.
    auto hash=approvedHash(menuSeal,0);
    return verifiedCode(parent,hash) && getppid()==parent;
}

// XPC already requires the exact worker CDHash. Recheck the running parent's
// approval independently before a new descriptor crosses the privilege boundary.
inline bool approvedWorker(pid_t worker,uid_t user) {
    proc_bsdinfo info{};
    if(!installed(worker,workerBinary) ||
       proc_pidinfo(worker,PROC_PIDTBSDINFO,0,&info,sizeof(info))!=sizeof(info) ||
       info.pbi_uid!=user || info.pbi_ruid!=user || info.pbi_ppid<=1)return false;
    const auto parent=pid_t(info.pbi_ppid);
    return installed(parent,menuBinary) && verifiedCode(parent,approvedHash(menuSeal,0));
}
}
