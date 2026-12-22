// SPDX-License-Identifier: MIT
// Per-volume user process. Only this process receives the exclusive disk
// descriptor. Never give a file descriptor, disk path or RPC key to the UI.
#include "Takeover.hpp"
#include "KernelMount.hpp"
#include "Rename.hpp"
#ifdef DISKBRIDGE_DRAG
#include "MenuIdentity.hpp"
#endif
#include <charconv>
#include <sysexits.h>
#ifdef DISKBRIDGE_DIRECT_TRIAL
#include "TrialPolicy.hpp"
#include "TrialTiming.hpp"
#endif

namespace direct {
static volatile sig_atomic_t leaving=0;
#ifdef DISKBRIDGE_DRAG
static const InstalledCopy installation;
#endif
static void notify(const char* event,const std::string& value={}) {
    std::cout<<event<<'\t'<<value<<std::endl;
}
static uint64_t number(std::string_view text){
    uint64_t result=0;
    auto end=text.data()+text.size();
    auto parsed=std::from_chars(text.data(),end,result);
    return parsed.ec==std::errc{} && parsed.ptr==end?result:0;
}

enum class End { paused, ejected, removed, released, interrupted, renamed };
static End supervise(KernelMount& mount,Claim& claim,Disc& device,uint64_t endpoint,
                     const std::optional<std::string>& label,std::optional<LabelChange>& rename) {
    bool orphan=false,failed=false,disconnected=false;
    uint64_t inspected=nanos(),retry=0;
    for(;;){
        auto state=mount.status();
        if(state==Mounted::absent){
            if(disconnected)return End::removed;
            return mount.uncertain()?End::interrupted:End::ejected;
        }
        if(state==Mounted::foreign || state==Mounted::unsafe || !mount.alive())
            throw std::system_error(EIO,std::generic_category(),"mount changed");
        if(nanos()-inspected>=3'000'000'000ull){
            inspected=nanos();
            if(!isConsole(getuid()))leaving=1;
#ifdef DISKBRIDGE_DRAG
            if(!installation.present())leaving=1;
#endif
            if(!claim.owns()){
                disconnected=true;
                device.failed=true;
            }
        }
        if(device.failed && !failed){
            notify("stopped");failed=true;
        }
        pollfd control{orphan?-1:STDIN_FILENO,POLLIN,0};
        int result=poll(&control,1,500);
        char cmd=0;
        if(result>0 && control.revents){
            if(read(STDIN_FILENO,&cmd,1)!=1){orphan=true;leaving=1;}
        }
        if(cmd=='n'){
            rename=LabelChange::receive(STDIN_FILENO);
            if(!rename){
                // Never reinterpret bytes from a malformed frame as eject.
                orphan=true;leaving=1;cmd='p';
            }else{
                uint64_t live=0;
                if(!label || rename->before!=*label || leaving || disconnected || device.failed ||
                   !endpoint || mount.status(&live)!=Mounted::active || live!=endpoint ||
                   mount.uncertain() || !isConsole(getuid()) || !claim.owns()){
                    rename.reset();
                    notify("busy","changed");
                    continue;
                }
            }
        }
        if((leaving || disconnected) && nanos()>=retry)cmd='p';
        if(cmd!='p' && cmd!='e' && cmd!='r' && cmd!='n')continue;
        const char* refusal=nullptr;
        if(mount.unmount(&refusal,cmd=='n')){
            if(disconnected)return End::removed;
            if(cmd=='n')return End::renamed;
            return cmd=='p'?End::paused:cmd=='r'?End::released:End::ejected;
        }
        rename.reset();
        if(!orphan)notify("busy",refusal);
        retry=nanos()+5'000'000'000ull;
    }
}

static End expose(const Proof& before,const std::string& folder,Broker& broker,Claim& claim,
                  bool& safeRestore) {
    const auto& id=claim.id;
    OwnedFD file=broker.open(id,Access::write);
    Disc disc(file.fd,id.bytes,uint32_t(id.sector));
    auto current=probe(disc,folder);
    insist(before==current && claim.owns() && isConsole(getuid()) && !leaving,ESTALE,"recheck");
#ifdef DISKBRIDGE_DIRECT_TRIAL
    trial::validate(disc,current,id);
#endif
    // No changes before both admission checks and the controller flush succeed.
    disc.admitted=true;
    success(disc.sync(),"device flush");
    auto io=disc.callbacks(true);
    try {
        if(current.recover)notify("recovering");
        auto volume=openVolume(io,current.token,folder.c_str());
        LocalExport local;
        prepareExport(local,volume.get());
        insist(claim.owns() && isConsole(getuid()) && !leaving,ESTALE,"write state");
#ifdef DISKBRIDGE_DIRECT_TRIAL
        const auto physicalRoot=local.info.root;
        local.info.root=trial::scope(local.v,physicalRoot);
#ifdef DISKBRIDGE_TRIAL_CLEAR_EMPTY
        std::atomic_bool cleanPause=false;
        local.onTrialClosed=[&]{
            if(cleanPause.load() && !disc.failed && claim.owns() && isConsole(getuid()))
                (void)trial::retireIfEmpty(local.v,physicalRoot,local.info.root);
        };
#endif
        auto trace=timingFile(folder);
        local.samples=trace.get();
        local.flushTime=&disc.flushNanos;
#endif
        // The server owns the serialized DBVolume while running. Read the
        // actual label after recovery but before starting its thread.
        std::optional<std::string> label;
#ifndef DISKBRIDGE_DIRECT_TRIAL
        label=LabelChange::current(local.v);
#endif
        KernelMount mount(local,broker.path,broker.dev,broker.ino);
        mount.mount(true);
        // Export the actual on-disk label separately from the mount name,
        // which may include an unrelated collision suffix.
        uint64_t endpoint=0;
        std::optional<LabelChange> rename;
        if(mount.status(&endpoint)==Mounted::active && endpoint)
            notify("endpoint",std::to_string(endpoint));
        if(endpoint && label)notify("label",*label);
        notify("ready",broker.path);
        const End action=supervise(mount,claim,disc,endpoint,label,rename);
#if defined(DISKBRIDGE_DIRECT_TRIAL) && defined(DISKBRIDGE_TRIAL_CLEAR_EMPTY)
        cleanPause=action==End::paused && !leaving && !mount.uncertain() &&
                   mount.status()==Mounted::absent;
#endif
        notify("verifying");
        const auto previous=disc.readBytes.load();
        uint64_t last=0;
        mount.finish([&]{
            const auto read=(disc.readBytes.load()-previous)>>30;
            if(read>last)notify("verifiedGiB",std::to_string(last=read));
        });
        insist(action!=End::removed && claim.owns(),ENODEV,"removed");
        success(disc.sync(),"final flush");
        insist(!disc.failed && claim.owns(),EIO,"final check");
        if(mount.uncertain())return End::interrupted;
        if(action==End::renamed){
            // Server joined, db_finish succeeded and the file data is durable.
            // Never reacquire by name, or rename after an external unmount.
            insist(rename && label && rename->before==*label && !leaving &&
                   isConsole(getuid()) && mount.status()==Mounted::absent && claim.owns(),
                   ESTALE,"rename cancelled");
            notify("renaming");
            success(db_rename_closed(volume.get(),rename->before.c_str(),rename->after.c_str()),"rename");
            success(disc.sync(),"rename flush");
            insist(!disc.failed && claim.owns(),EIO,"rename verification");
        }
        return action;
    }catch(...){
        if(disc.touched || disc.failed)safeRestore=false;
        throw;
    }
}
// The permission assistant uses the normal, pinned read-only handoff. No
// disk claim, unmount, write grant, journal recovery, or namespace changes.
static int checkAccess(const MediaID& id){
    if(!isConsole(getuid()) || mountOf(id).use!=Use::nativeReadOnly)return EX_TEMPFAIL;
    Broker broker;
    std::optional<OwnedFD> file;
    try{file.emplace(broker.open(id,Access::inspect));}
    catch(const std::system_error& error){
        const int code=error.code().value();
        if(code==EACCES || code==EPERM)return EX_NOPERM;
        if(code==ENODEV || code==ESTALE || code==EBUSY)return EX_TEMPFAIL;
        return EX_UNAVAILABLE;
    }
#ifdef DISKBRIDGE_DIRECT_TRIAL
    Disc disc(file->fd,id.bytes,uint32_t(id.sector));
    const auto proof=probe(disc,journal());
    trial::validate(disc,proof,id);
#endif
    return inspect(id.child)==id && mountOf(id).use==Use::nativeReadOnly &&
           isConsole(getuid()) ? EX_OK : EX_TEMPFAIL;
}

static int run(const MediaID& id) {
    insist(isConsole(getuid()),EACCES,"inactive session");
    auto where=mountOf(id);
    insist(where.use==Use::nativeReadOnly,EBUSY,"driver");
    notify("checking");
    auto folder=journal();
    Broker broker;
    Claim claim(id);
    auto before=[&] {
        OwnedFD file=broker.open(id,Access::inspect);
        Disc disc(file.fd,id.bytes,uint32_t(id.sector));
        auto verified=probe(disc,folder);
#ifdef DISKBRIDGE_DIRECT_TRIAL
        trial::validate(disc,verified,id);
#endif
        return verified;
    }();
    bool restore=true;
    End action;
    try {
        insist(!leaving,ECANCELED,"cancelled");
        notify("acquiring");
        claim.acquire(where);
        action=expose(before,folder,broker,claim,restore);
    }catch(...){
        broker.relinquish(id);
        if(restore && !claim.restore())notify("detached");
        throw;
    }
    // At this point db_finish has verified all committed data, the device has
    // flushed its cache, and the user-mode writer and raw descriptor are gone.
    broker.relinquish(id);
    claim.release();
    if(action==End::renamed){
        // A lost native mount is not a failed write. Report the two outcomes
        // separately and let the menu re-admit only the original attachment.
        auto restored=claim.restore()?mountOf(id):Location{};
        if(restored.use==Use::nativeReadOnly && restored.path.starts_with("/Volumes/") &&
           volumeName(std::string_view(restored.path).substr(9)))notify("renamed",restored.path);
        else notify("renameOffline");
    }else if(action==End::paused || action==End::interrupted){
        insist(claim.restore(),EIO,"remount");
        notify(action==End::paused?"paused":"interrupted");
    }else if(action==End::ejected){
        if(claim.eject())notify("ejected");
        else notify("disconnected");
    }else notify("released");
    return 0;
}
}

int main(int argc,char**argv)try {
    using namespace direct;
    const bool checking=argc==5 && std::string_view(argv[4])=="--check-access";
    if((argc!=4 && !checking) || getuid()==0 || geteuid()!=getuid() || !installed(getpid(),workerBinary))
        return EX_NOPERM;
#if defined(DISKBRIDGE_DRAG)
    if(!installation.present() || !approvedMenu(getppid()))return EX_NOPERM;
#else
    if(!installed(getppid(),menuBinary))return EX_NOPERM;
#endif
    signal(SIGPIPE,SIG_IGN);
    // A read-only permission probe has no mount or journal to drain. Let
    // the assistant's timeout stop a stalled probe even during XPC.
    if(!checking){
        signal(SIGTERM,[](int){leaving=1;});
        signal(SIGHUP,[](int){leaving=1;});
    }
    umask(077);
    // Channel I/O threads inherit the foreground file operation QoS.
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED,0);
    auto id=inspect(argv[1]);
    insist(id && id->media==number(argv[2]) && id->parent==number(argv[3]),ESTALE,"attachment");
    return checking?checkAccess(*id):run(*id);
}catch(const std::system_error& e){
    direct::notify("failed",std::to_string(e.code().value())+" "+e.what());
    return EX_IOERR;
}catch(const std::exception& e){
    direct::notify("failed",std::string("5 ")+e.what());
    return EX_SOFTWARE;
}catch(...){
    direct::notify("failed","5 unknown");return EX_SOFTWARE;
}
