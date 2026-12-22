// SPDX-License-Identifier: MIT
#pragma once
#include <xpc/xpc.h>
#include <string>
#include <string_view>
#include <libproc.h>
#include <sys/stat.h>
#include <array>
#include <climits>
#include <cstdlib>

namespace direct {
inline constexpr char service[]="app.diskbridge.direct.access";
inline constexpr char workerID[]="app.diskbridge.direct.volume";
inline constexpr char menuBinary[]="/Applications/Disk Bridge.app/Contents/MacOS/Disk Bridge";
inline constexpr char workerBinary[]="/Applications/Disk Bridge.app/Contents/Helpers/DiskBridgeVolume";
inline bool validHash(std::string_view s) {
    return s.size()==40 && s.find_first_not_of("0123456789abcdefABCDEF")==s.npos;
}
inline bool pin(xpc_connection_t peer,const std::string& name,const std::string& hash) {
    if(!validHash(hash) || name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=name.npos)
        return false;
    const auto req="identifier \""+name+"\" and cdhash H\""+hash+"\"";
    return xpc_connection_set_peer_code_signing_requirement(peer,req.c_str())==0;
}
inline bool localFile(const char* path,struct stat& st,bool executable) {
    std::array<char,PATH_MAX> resolved{};
    return !lstat(path,&st) && S_ISREG(st.st_mode) && st.st_nlink==1 && !(st.st_mode&06022) &&
           bool(st.st_mode&0111)==executable && realpath(path,resolved.data()) &&
           std::string_view(path)==resolved.data();
}
inline bool installed(pid_t pid,std::string_view fixed) {
    std::array<char,PROC_PIDPATHINFO_MAXSIZE> buf{};
    if(pid<=1 || proc_pidpath(pid,buf.data(),int(buf.size()))<=0 || fixed!=buf.data())return false;
    struct stat st{};
#ifdef DISKBRIDGE_DRAG
    // Finder copies can be user-owned. The caller must also pass the
    // live code requirement and the root-owned approval below.
    return (fixed==workerBinary || fixed==menuBinary) && localFile(buf.data(),st,true);
#else
    return !lstat(buf.data(),&st) && S_ISREG(st.st_mode) && st.st_uid==0 && !(st.st_mode&0022);
#endif
}
}
