// SPDX-License-Identifier: MIT
#pragma once
#include "Lease.hpp"
#include "Media.hpp"
#include <dispatch/dispatch.h>

namespace direct {
struct Message {
    xpc_object_t value;
    explicit Message(xpc_object_t o):value(o){}
    Message(const Message&)=delete;
    ~Message(){if(value)xpc_release(value);}
};

// The URL is a reply from the root-owned broker. A caller may only request
// the two fixed transitions for the attachment approved by Disk Arbitration.
struct Broker {
    xpc_connection_t peer;
    std::string path;
    uint32_t dev=0;
    uint64_t ino=0;
    Broker():peer(xpc_connection_create_mach_service(service,nullptr,
                                                      XPC_CONNECTION_MACH_SERVICE_PRIVILEGED)){
        insist(peer,ENOTCONN,"access service");
        xpc_connection_set_event_handler(peer,^(xpc_object_t){});
        xpc_connection_activate(peer);
    }
    Broker(const Broker&)=delete;
    ~Broker(){xpc_connection_cancel(peer);xpc_release(peer);}
    void relinquish(const MediaID& id){
        if(path.empty())return;
        Message query(releasePoint(id));
        Message result(xpc_connection_send_message_with_reply_sync(peer,query.value));
        // A name collision must never cause a forced removal. Disk
        // Arbitration may choose a suffix when restoring the native volume.
        if(result.value && xpc_get_type(result.value)==XPC_TYPE_DICTIONARY &&
           !xpc_dictionary_get_int64(result.value,"errno"))path.clear();
    }
    OwnedFD open(const MediaID& id,Access mode) {
        Message query(request(id,mode));
        Message response(xpc_connection_send_message_with_reply_sync(peer,query.value));
        auto r=response.value;
        insist(r && xpc_get_type(r)==XPC_TYPE_DICTIONARY && xpc_connection_get_euid(peer)==0,
               ENOTCONN,"access service");
        success(int(xpc_dictionary_get_int64(r,"errno")),"access");
        OwnedFD fd(xpc_dictionary_dup_fd(r,"media"));
        insist(fd.fd>=0 && !fcntl(fd.fd,F_SETFD,FD_CLOEXEC) && descriptor(fd.fd,id,mode) &&
               inspect(id.child)==id && available(mountOf(id).use,mode),ESTALE,"media handoff");
        if(mode==Access::write) {
            auto name=field(r,"point");
            insist(volumeName(name),EACCES,"mount folder");
            path="/Volumes/"+name;
            dev=uint32_t(xpc_dictionary_get_uint64(r,"dev"));
            ino=xpc_dictionary_get_uint64(r,"ino");
            insist(dev && ino,EACCES,"mount identity");
        }
        return fd;
    }
};

class Claim {
    CF<DASessionRef> session;
    CF<DADiskRef> disk;
    bool owned=false,removed=false;
    struct Reply {
        dispatch_semaphore_t signal=dispatch_semaphore_create(0);
        std::atomic<int> status{EBUSY};
        ~Reply(){dispatch_release(signal);}
        static void done(DADiskRef,DADissenterRef refusal,void* data) {
            auto& result=*static_cast<Reply*>(data);
            result.status=refusal?int(DADissenterGetStatus(refusal)):0;
            dispatch_semaphore_signal(result.signal);
        }
        bool wait(){
            // The callback must not outlive its context.
            dispatch_semaphore_wait(signal,DISPATCH_TIME_FOREVER);
            return status==0;
        }
    };
public:
    const MediaID id;
    explicit Claim(const MediaID& target)
        :session(DASessionCreate(nullptr)),
         disk(session.value?DADiskCreateFromBSDName(nullptr,session,target.child.c_str()):nullptr),
         id(target){
        insist(session.value && disk.value && same(),ESTALE,"attachment");
        DASessionSetDispatchQueue(session,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0));
    }
    Claim(const Claim&)=delete;
    ~Claim(){release();DASessionSetDispatchQueue(session,nullptr);}
    bool same()const {
        IO media(DADiskCopyIOMedia(disk));
        uint64_t reg=0;
        return media.value && !IORegistryEntryGetRegistryEntryID(media,&reg) && reg==id.media &&
               inspect(id.child)==id;
    }
    void acquire(const Location& previous){
        auto live=mountOf(id);
        insist(same() && previous.use==Use::nativeReadOnly && live.use==previous.use &&
               previous.path==live.path && isConsole(getuid()) && !DADiskIsClaimed(disk),
               EBUSY,"read-only mount changed");
        Reply unmount;
        DADiskUnmount(disk,kDADiskUnmountOptionDefault,Reply::done,&unmount);
        insist(unmount.wait(),EBUSY,"busy");
        removed=true;
        insist(same() && mountOf(id).use==Use::unmounted,ESTALE,"changed after unmount");
        Reply claim;
        DADiskClaim(disk,kDADiskClaimOptionDefault,[](DADiskRef,void*)->DADissenterRef {
            return DADissenterCreate(nullptr,kDAReturnBusy,CFSTR("DiskBridge is using this NTFS volume"));
        },nullptr,Reply::done,&claim);
        owned=claim.wait();
        insist(owns(),EBUSY,"claim");
    }
    bool owns()const {
        return owned && DADiskIsClaimed(disk) && same() && mountOf(id).use==Use::unmounted;
    }
    void release(){
        if(owned){DADiskUnclaim(disk);owned=false;}
    }
    bool restore(){
        release();
        if(!removed)return true;
        if(!same() || mountOf(id).use!=Use::unmounted || DADiskIsClaimed(disk))return false;
        Reply result;
        CFStringRef flags[]={CFSTR("rdonly"),nullptr};
        DADiskMountWithArguments(disk,nullptr,kDADiskMountOptionDefault,Reply::done,&result,flags);
        return result.wait() && same() && mountOf(id).use==Use::nativeReadOnly;
    }
    bool eject(){
        release();
        if(!removed || !same() || mountOf(id).use!=Use::unmounted || DADiskIsClaimed(disk))return false;
        // No whole-disk unmount. Disk Arbitration refuses eject if another
        // partition on the same physical disk is still in use.
        CF whole(DADiskCopyWholeDisk(disk));
        if(!whole.value || !same())return false;
        Reply result;
        DADiskEject(whole,kDADiskEjectOptionDefault,Reply::done,&result);
        return result.wait();
    }
};
}
