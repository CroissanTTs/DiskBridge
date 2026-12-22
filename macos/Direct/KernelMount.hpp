// SPDX-License-Identifier: MIT
#pragma once
#include "Media.hpp"
#include "../../native/transport/local_export.hpp"
#include <spawn.h>
#include <sys/wait.h>
#include <future>
#include <thread>
#include <uuid/uuid.h>

namespace direct {
// The production export always starts at the root reported by the NTFS
// engine. No label, path, preference or incoming request can select it.
inline void prepareExport(LocalExport& dst,DBVolume* volume){
    dst.v=volume;
    success(db_state(volume,&dst.info),"write state");
    insist(dst.info.root && dst.info.writable && !dst.info.pending && !dst.info.stopped,EROFS,"write state");
}
inline bool mountCommand(std::vector<std::string> args) {
    // Never invoke a command interpreter or pass through the GUI environment.
    if(args.empty() || (args[0]!="/sbin/mount_nfs" && args[0]!="/sbin/umount"))return false;
    std::vector<char*> a;
    for(auto& part:args)a.push_back(part.data());
    a.push_back(nullptr);
    char path[]="PATH=/usr/bin:/bin:/usr/sbin:/sbin",locale[]="LC_ALL=C";
    char* env[]={path,locale,nullptr};
    posix_spawnattr_t attr{};
    posix_spawn_file_actions_t files{};
    if(posix_spawnattr_init(&attr))return false;
    if(posix_spawn_file_actions_init(&files)){posix_spawnattr_destroy(&attr);return false;}
    pid_t pid=-1;
    bool ok=!posix_spawnattr_setflags(&attr,POSIX_SPAWN_CLOEXEC_DEFAULT) &&
            !posix_spawn_file_actions_addopen(&files,0,"/dev/null",O_RDONLY,0) &&
            !posix_spawn_file_actions_adddup2(&files,2,1) &&
            !posix_spawn_file_actions_addinherit_np(&files,2) &&
            !posix_spawn(&pid,a[0],&files,&attr,a.data(),env);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    if(!ok)return false;
    int status=0;
    for(;;){
        if(waitpid(pid,&status,0)==pid)return WIFEXITED(status) && !WEXITSTATUS(status);
        if(errno!=EINTR)return false;
    }
}

enum class Mounted { absent, active, unsafe, foreign, unknown };
class KernelMount {
    LocalExport& view;
    std::string point,dir,share;
    uint32_t dev;
    uint64_t ino;
    int stop[2]={-1,-1};
    std::thread thread;
    std::atomic<bool> ended=false;
    std::exception_ptr failure;
    std::promise<void> ready,finished;

    void server() noexcept {
        try {
            serve(view,"mount",stop[0],[this]{ready.set_value();},dir);
        }catch(...){
            failure=std::current_exception();
            try{ready.set_exception(failure);}catch(...){}
        }
        ended=true;
        finished.set_value();
    }
    void join() noexcept {
        if(stop[1]>=0){close(stop[1]);stop[1]=-1;}
        if(thread.joinable())thread.join();
        if(stop[0]>=0){close(stop[0]);stop[0]=-1;}
        if(!dir.empty()){
            // A server that failed before entering the loop may leave its socket.
            auto path=dir+"/svc";
            struct stat st{};
            if(!lstat(path.c_str(),&st) && S_ISSOCK(st.st_mode) && st.st_uid==getuid())unlink(path.c_str());
            rmdir(dir.c_str());
            dir.clear();
        }
    }
public:
    KernelMount(LocalExport& v,std::string path,uint32_t host,uint64_t identity)
        :view(v),point(std::move(path)),dev(host),ino(identity){
        uuid_t id;
        uuid_string_t text;
        uuid_generate_random(id);
        uuid_unparse_lower(id,text);
        // Finder uses the final NFS export component as its desktop name.
        // Use the reserved mount name (including any collision suffix), while
        // keeping the unique session prefix and exact export match intact.
        const auto slash=point.rfind('/');
        insist(slash!=std::string::npos,EINVAL,"missing mount name");
        const auto name=std::string_view(point).substr(slash+1);
        insist(volumeName(name),EINVAL,"invalid mount name");
        share=std::string("/DiskBridge-")+text+"/";
        share.append(name);
        view.exportName=share;
    }
    ~KernelMount(){join();}
    bool alive()const{return !ended;}
    bool uncertain()const{return view.delivery.uncertain();}
    Mounted status(uint64_t* endpoint=nullptr)const {
        if(endpoint)*endpoint=0;
        struct statfs* raw=nullptr;
        int count=getmntinfo_r_np(&raw,MNT_NOWAIT);
        std::unique_ptr<struct statfs,decltype(&free)> list(raw,free);
        if(!raw || count<=0)return Mounted::unknown;
        for(int i=0;i<count;++i){
            const auto& row=raw[i];
            if(row.f_mntonname!=point)continue;
            if(std::string_view(row.f_fstypename)!="nfs" ||
               std::string_view(row.f_mntfromname)!="<"+dir+"/svc>:"+share)return Mounted::foreign;
            constexpr uint32_t expected=MNT_NOSUID|MNT_NODEV|MNT_NOEXEC;
            if((row.f_flags&(expected|MNT_RDONLY))!=expected || row.f_owner!=getuid())return Mounted::unsafe;
            static_assert(sizeof(row.f_fsid)==sizeof(uint64_t));
            if(endpoint)std::memcpy(endpoint,&row.f_fsid,sizeof(*endpoint));
            return Mounted::active;
        }
        return Mounted::absent;
    }
    bool samePoint()const {
        struct stat st{};
        return !lstat(point.c_str(),&st) && S_ISDIR(st.st_mode) && st.st_uid==getuid() &&
               !(st.st_mode&0077) && uint32_t(st.st_dev)==dev && st.st_ino==ino;
    }
    void mount(bool browse) {
        insist(!thread.joinable() && status()==Mounted::absent && samePoint(),ESTALE,"mount point");
        char name[]="/private/tmp/db-svc-XXXXXXXX";
        insist(mkdtemp(name)!=nullptr,errno,"socket directory");
        dir=name;
        insist(!pipe(stop),errno,"local stop pipe");
        auto signal=ready.get_future();
        thread=std::thread([this]{server();});
        signal.get();
        const auto socket=dir+"/svc";
        auto options="vers=3,proto=ticotsord,port="+socket+",mountport="+socket+
            ",timeo=50,retrans=2,retrycnt=0,locallocks,deadtimeout=20,noexec,nosuid,nodev,rwsize=1048576";
        if(!browse)options+=",nobrowse";
        insist(status()==Mounted::absent && samePoint(),ESTALE,"mount point changed");
        const bool success=mountCommand({"/sbin/mount_nfs","-o",options,":"+share,point});
        if(!success || status()!=Mounted::active || !alive()){
            unmount();
            insist(false,EIO,"local mount");
        }
    }
    bool unmount(const char** refusal=nullptr,bool mustInitiate=false)const {
        if(refusal)*refusal="unknown";
        auto s=status();
        if(s==Mounted::absent)return !mustInitiate;
        if(mustInitiate && s!=Mounted::active)return false;
        if(s!=Mounted::active && s!=Mounted::unsafe){
            if(refusal && s==Mounted::foreign)*refusal="changed";
            return false;
        }
        if(!::unmount(point.c_str(),0))return status()==Mounted::absent;
        const int code=errno;
        // The unprivileged macOS tool also notifies mountd on a normal unmount.
        if(code==EBUSY || status()!=s){
            auto after=status();
            if(refusal && after==s && code==EBUSY)*refusal="in-use";
            if(refusal && after==Mounted::foreign)*refusal="changed";
            return !mustInitiate && after==Mounted::absent;
        }
        // The helper can fail for a different reason from the syscall.
        // Keep the final cause unknown unless the mount itself changed.
        bool accepted=mountCommand({"/sbin/umount",point});
        auto after=status();
        if(refusal && after==Mounted::foreign)*refusal="changed";
        return (!mustInitiate || accepted) && after==Mounted::absent;
    }
    void finish(const std::function<void()>& progress={}){
        insist(status()==Mounted::absent,EBUSY,"volume in use");
        if(thread.joinable() && progress){
            auto done=finished.get_future();
            if(stop[1]>=0){close(stop[1]);stop[1]=-1;}
            while(done.wait_for(std::chrono::milliseconds(800))==std::future_status::timeout)
                progress();
        }
        join();
        if(failure)std::rethrow_exception(failure);
    }
};
}
