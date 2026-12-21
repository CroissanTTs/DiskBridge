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
    std::array<char,PROC_PIDPATHINFO_MAXSIZE> path{};
    if(parent<=1 || parent!=getppid() || proc_pidpath(parent,path.data(),int(path.size()))<=0 ||
       std::string_view(path.data())!=menuBinary)return false;
    // A child is reparented to launchd if the original menu exited.
    auto hash=approvedHash(menuSeal,0);
    return verifiedCode(parent,hash) && getppid()==parent;
}
}
