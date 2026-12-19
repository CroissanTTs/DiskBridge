// SPDX-License-Identifier: MIT
#pragma once
#include "Device.hpp"
#include "Peer.hpp"
#include <cstring>

namespace direct {
// The caller cannot specify a device path, mount point, user ID or process to run.
// One connection can inspect one mounted disk and take it over once.
struct Session {
    std::optional<MediaID> probe;
    std::string name;
    bool handed=false;
    bool next(const MediaID& id,Access a) const {
        return !handed && id.coherent() && (a==Access::inspect?!probe:probe==id);
    }
    bool accept(const MediaID& id,Access a,const Location& loc){
        if(!next(id,a) || !available(loc.use,a))return false;
        if(a==Access::inspect) {
            if(!loc.path.starts_with("/Volumes/") || !volumeName(string_view(loc.path).substr(9)))
                return false;
            probe=id;
            name=loc.path.substr(9);
        } else handed=true;
        return true;
    }
};

inline xpc_object_t request(const MediaID& id,Access a){
    auto msg=xpc_dictionary_create_empty();
    xpc_dictionary_set_string(msg,"bsd",id.child.c_str());
    xpc_dictionary_set_uint64(msg,"media",id.media);
    xpc_dictionary_set_uint64(msg,"parent",id.parent);
    xpc_dictionary_set_uint64(msg,"access",a==Access::inspect?1:2);
    return msg;
}
inline std::string field(xpc_object_t msg,const char *k) {
    auto s=xpc_dictionary_get_string(msg,k);
    if(!s || !*s || strlen(s)>200 || strlen(s)!=xpc_string_get_length(xpc_dictionary_get_value(msg,k)))
        return {};
    return s;
}
inline std::optional<Access> decode(xpc_object_t msg,const MediaID& actual){
    if(!actual.coherent() || xpc_get_type(msg)!=XPC_TYPE_DICTIONARY || xpc_dictionary_get_count(msg)!=4 ||
       field(msg,"bsd")!=actual.child || xpc_dictionary_get_uint64(msg,"media")!=actual.media ||
       xpc_dictionary_get_uint64(msg,"parent")!=actual.parent)return {};
    switch(xpc_dictionary_get_uint64(msg,"access")){
        case 1:return Access::inspect;
        case 2:return Access::write;
        default:return {};
    }
}
// This transition can only release this connection's own empty mount
// directory. It cannot request any pathname or any additional descriptor.
inline xpc_object_t releasePoint(const MediaID& id) {
    auto msg=request(id,Access::write);
    xpc_dictionary_set_uint64(msg,"access",3);
    return msg;
}
inline bool releasing(xpc_object_t msg,const MediaID& actual) {
    return actual.coherent() && xpc_get_type(msg)==XPC_TYPE_DICTIONARY &&
           xpc_dictionary_get_count(msg)==4 && field(msg,"bsd")==actual.child &&
           xpc_dictionary_get_uint64(msg,"media")==actual.media &&
           xpc_dictionary_get_uint64(msg,"parent")==actual.parent &&
           xpc_dictionary_get_uint64(msg,"access")==3;
}
struct MountPoint {
    int base=-1;
    dev_t dev{};
    ino_t ino{};
    std::string name;
    MountPoint()=default;
    MountPoint(const MountPoint&)=delete;
    MountPoint& operator=(const MountPoint&)=delete;
    bool reserve(int dir,std::string_view label,uid_t uid) {
        if(!name.empty() || base>=0 || !volumeName(label))return false;
        base=fcntl(dir,F_DUPFD_CLOEXEC,3);
        if(base<0)return false;
        for(int i=0;i<=99;++i){
            auto component=std::string(label)+(i?" "+std::to_string(i):"");
            if(!volumeName(component))return false;
            if(mkdirat(base,component.c_str(),0700)){
                if(errno==EEXIST)continue;
                return false;
            }
            OwnedFD f(openat(base,component.c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
            struct stat st{};
            if(f.fd<0 || fstat(f.fd,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() ||
               (st.st_mode&0777)!=0700)return false;
            name=component;
            dev=st.st_dev;
            ino=st.st_ino;
            if(st.st_uid!=uid && fchown(f.fd,uid,gid_t(-1)))return false;
            return true;
        }
        return false;
    }
    bool remove(){
        if(name.empty())return true;
        struct stat st{};
        if(base<0 || fstatat(base,name.c_str(),&st,AT_SYMLINK_NOFOLLOW) || st.st_ino!=ino ||
           st.st_dev!=dev || !S_ISDIR(st.st_mode) || unlinkat(base,name.c_str(),AT_REMOVEDIR))
            return false;
        name.clear();
        return true;
    }
    ~MountPoint(){remove();if(base>=0)close(base);}
};
}
