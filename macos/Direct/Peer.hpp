// SPDX-License-Identifier: MIT
#pragma once
#include <xpc/xpc.h>
#include <string>
#include <string_view>
#include <libproc.h>
#include <sys/stat.h>
#include <array>

namespace direct {
inline constexpr char service[]="app.diskbridge.direct.access";
inline constexpr char workerID[]="app.diskbridge.direct.volume";
inline constexpr char menuBinary[]="/Applications/Disk Bridge.app/Contents/MacOS/Disk Bridge";
#if defined(DISKBRIDGE_DRAG)
inline constexpr char workerBinary[]="/Library/PrivilegedHelperTools/DiskBridge Access.app/Contents/Helpers/DiskBridgeVolume";
#else
inline constexpr char workerBinary[]="/Applications/Disk Bridge.app/Contents/Helpers/DiskBridgeVolume";
#endif
inline bool validHash(std::string_view s) {
    return s.size()==40 && s.find_first_not_of("0123456789abcdefABCDEF")==s.npos;
}
inline bool pin(xpc_connection_t peer,const std::string& name,const std::string& hash) {
    if(!validHash(hash) || name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=name.npos)
        return false;
    const auto req="identifier \""+name+"\" and cdhash H\""+hash+"\"";
    return xpc_connection_set_peer_code_signing_requirement(peer,req.c_str())==0;
}
inline bool installed(pid_t pid,std::string_view fixed) {
    std::array<char,PROC_PIDPATHINFO_MAXSIZE> buf{};
    if(pid<=1 || proc_pidpath(pid,buf.data(),int(buf.size()))<=0 || fixed!=buf.data())return false;
    struct stat st{};
    return !lstat(buf.data(),&st) && S_ISREG(st.st_mode) && st.st_uid==0 && !(st.st_mode&0022);
}
}
