// SPDX-License-Identifier: MIT
// Minimal system service. No shell, filesystem engine, arbitrary file operations,
// caller-provided paths, network listeners or persistent writable device handles.
#include "Lease.hpp"
#ifdef DISKBRIDGE_DRAG
#include "MenuIdentity.hpp"
#endif
#include <cerrno>
#include <cstdlib>
#include <sysexits.h>

#ifndef DB_WORKER_HASH
#error Build the access service after sealing the volume worker
#endif

namespace direct {
#ifdef DISKBRIDGE_DRAG
static ServiceActivity activity;
static void scheduleIdleExit() {
    auto ticket=activity.ticket();
    if(!activity.idle(ticket))return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,15*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if(activity.idle(ticket))exit(EXIT_SUCCESS);
    });
}
#endif
static bool bootSector(int fd,uint64_t size){
    alignas(4096) std::array<uint8_t,4096> sector{};
    return size<=sector.size() && pread(fd,sector.data(),size,0)==ssize_t(size) &&
           !memcmp(sector.data()+3,"NTFS    ",8) && sector[510]==0x55 && sector[511]==0xaa;
}
struct Lease {
    Session sequence;
    MountPoint point;
    bool closed=false;
#ifdef DISKBRIDGE_DRAG
    InstalledCopy installation;
    Lease(){activity.open();}
    ~Lease(){
        dispatch_async(dispatch_get_main_queue(),^{activity.close();scheduleIdleExit();});
    }
#endif
    int handle(xpc_connection_t peer,xpc_object_t message,xpc_object_t reply) {
        if(closed)return EACCES;
        uid_t uid=xpc_connection_get_euid(peer);
        if(uid==0)return EACCES;
        // Release can only remove the empty directory reserved by this
        // exact pinned connection. Keep it available during app removal.
        if(sequence.handed && sequence.probe && releasing(message,*sequence.probe)){
            closed=true;
            return point.remove()?0:EBUSY;
        }
        if(!isConsole(uid))return EACCES;
#ifdef DISKBRIDGE_DRAG
        if(!installation.present() || !approvedWorker(xpc_connection_get_pid(peer),uid))return EACCES;
#else
        if(!installed(xpc_connection_get_pid(peer),workerBinary))return EACCES;
#endif
        const auto id=inspect(field(message,"bsd"));
        if(!id)return ENODEV;
        const auto a=decode(message,*id);
        if(!a || !sequence.next(*id,*a))return EINVAL;
        auto where=mountOf(*id);
        if(!sequence.accept(*id,*a,where))return EBUSY;
        int options=(*a==Access::write?O_RDWR|O_EXLOCK:O_RDONLY)|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK;
        OwnedFD handle(open(("/dev/r"+id->child).c_str(),options));
        if(handle.fd<0)return errno;
        if(!descriptor(handle.fd,*id,*a) || !bootSector(handle.fd,id->sector))return EFTYPE;
        if(inspect(id->child)!=id || !available(mountOf(*id).use,*a) || !isConsole(uid))return ESTALE;
#ifdef DISKBRIDGE_DRAG
        if(!installation.present())return ESTALE;
#endif
        if(*a==Access::write) {
            OwnedFD volumes(open("/Volumes",O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC|O_RDONLY));
            struct stat st{};
            if(volumes.fd<0 || fstat(volumes.fd,&st) || st.st_uid || st.st_mode&0022 ||
               !point.reserve(volumes.fd,sequence.name,uid))return EEXIST;
            xpc_dictionary_set_string(reply,"point",point.name.c_str());
            xpc_dictionary_set_uint64(reply,"dev",uint32_t(point.dev));
            xpc_dictionary_set_uint64(reply,"ino",point.ino);
        }
        xpc_dictionary_set_fd(reply,"media",handle.fd);
        return 0;
    }
};

static void acceptConnection(xpc_object_t object){
    if(xpc_get_type(object)!=XPC_TYPE_CONNECTION)return;
    auto peer=static_cast<xpc_connection_t>(object);
    auto lease=std::make_shared<Lease>();
    auto queue=dispatch_queue_create("app.diskbridge.direct.lease",DISPATCH_QUEUE_SERIAL);
    xpc_connection_set_target_queue(peer,queue);
    dispatch_release(queue);
    xpc_connection_set_event_handler(peer,^(xpc_object_t msg){
        if(xpc_get_type(msg)!=XPC_TYPE_DICTIONARY)return;
        auto response=xpc_dictionary_create_reply(msg);
        if(!response)return;
        int result=EIO;
        try {result=lease->handle(peer,msg,response);}catch(...){}
        xpc_dictionary_set_int64(response,"errno",result);
        xpc_connection_send_message(peer,response);
        xpc_release(response);
        // Do not cancel a queued error before the client can receive it.
        // Deny any further transitions until it closes its connection.
        if(result)lease->closed=true;
    });
    xpc_connection_activate(peer);
}
}

int main(){
    if(geteuid()!=0 || getuid()!=0 || getppid()!=1)return EX_NOPERM;
    umask(077);
    const auto child=xpc_connection_create_mach_service(direct::service,dispatch_get_main_queue(),
                                                      XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if(!child || !direct::pin(child,direct::workerID,DB_WORKER_HASH))return EX_CONFIG;
    xpc_connection_set_event_handler(child,^(xpc_object_t o){direct::acceptConnection(o);});
    xpc_connection_activate(child);
#ifdef DISKBRIDGE_DRAG
    direct::scheduleIdleExit();
#endif
    dispatch_main();
}
