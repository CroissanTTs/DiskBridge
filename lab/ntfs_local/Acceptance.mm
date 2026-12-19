// SPDX-License-Identifier: MIT
// Optional acceptance client. No device APIs. Bind to the private trial
// export, a random 4 KiB marker, an owned log folder and a new subdirectory.
#include "ClientEvents.hpp"
#include "wide_cleanup.hpp"
#include <atomic>
#include <iostream>
#include <thread>

using namespace dbbench;
namespace {
std::string sourceAt(const std::string& path){
    struct statfs *p=nullptr;
    int n=getmntinfo_r_np(&p,MNT_NOWAIT);
    std::unique_ptr<struct statfs,decltype(&free)> hold(p,free);
    for(int i=0;p && i<n;++i){
        auto& row=p[i];
        if(path!=row.f_mntonname)continue;
        const auto flags=MNT_NODEV|MNT_NOSUID|MNT_NOEXEC;
        std::string from=row.f_mntfromname;
        if(row.f_owner==getuid() && !strcmp(row.f_fstypename,"nfs") &&
           (row.f_flags&(flags|MNT_RDONLY))==flags && from.starts_with("</private/tmp/db-svc-") &&
           from.find("/svc>:/DiskBridge-")!=std::string::npos)return from;
    }
    return {};
}
struct Plan {
    std::string path,source,marker,mode;
    File parent,out;
    std::atomic<bool> done=false;
    explicit Plan(char **argv):path(argv[1]),source(sourceAt(path)),marker(argv[2]),mode(argv[3]),
        parent(logDirectory(argv[4])),out(openat(parent.fd,"result.jsonl",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600)){
        need(!source.empty() && marker.size()==64 && marker.find_first_not_of("0123456789abcdef")==marker.npos,
             "unrecognized mount");
        need(mode=="smoke" || mode=="full" || mode=="single" || mode=="project" || mode=="short" ||
             (mode.starts_with("release-") && mode.size()==72),"mode");
        bool image=path.starts_with("/private/tmp/db41-") && path.ends_with("/Test");
        need(image?mode=="smoke":(path.starts_with("/Volumes/Data") && path.find('/',9)==path.npos),
             "not an acceptance mount");
    }
    static int logDirectory(const char *value){
        char actual[PATH_MAX]{};
        std::string dir=value;
        need(realpath(value,actual) && actual==dir && dir.find("/.scratch/auto-adhoc-41/run-")!=dir.npos,
             "not a private log folder");
        struct stat st{};
        need(!lstat(actual,&st) && S_ISDIR(st.st_mode) && st.st_uid==getuid() && !(st.st_mode&0077),
             "unsafe log directory");
        int outputDir=open(actual,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
        io(outputDir>=0,"log directory");
        return outputDir;
    }
    void log(const std::string& line)const {
        std::string record=line+"\n";
        io(write(out.fd,record.data(),record.size())==ssize_t(record.size()),"log");
    }
    void guard(const Folder& root)const {
        need(sourceAt(path)==source,"private mount changed");
        struct stat st{};
        need(!lstat(path.c_str(),&st) && st.st_dev==root.dev && st.st_ino==root.id,"root identity changed");
        auto f=root.openFile("marker.bin",false,false);
        (void)f.identity(root.dev,4096);
        std::array<uint8_t,4096> b{};
        need(pread(f.fd,b.data(),b.size(),0)==ssize_t(b.size()) && hex(sha(b.data(),b.size()))==marker,
             "wrong marker");
        f.finish();
    }
    void execute() {
        Folder root(open(path.c_str(),O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
        guard(root);
        if(mode.starts_with("release-")){
            File list(openat(parent.fd,"plan.txt",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
            struct stat info{};
            need(!fstat(list.fd,&info) && S_ISREG(info.st_mode) && info.st_uid==getuid() &&
                 info.st_nlink==1 && !(info.st_mode&0077) && info.st_size>0 && info.st_size<65536 &&
                 info.st_dev!=root.dev,"cleanup manifest");
            std::string plan(size_t(info.st_size),' ');
            need(pread(list.fd,plan.data(),plan.size(),0)==info.st_size &&
                 mode=="release-"+hex(sha(plan.data(),plan.size())),"manifest changed");
            list.finish();
            U count=0;
            Cleanup cleanup(plan);
            log("{\"checking_retained_samples\":true}");
            cleanup.run(root,[&]{guard(root);},[&](U n){
                auto old=count;
                count+=n;
                if(old/(4*GiB)!=count/(4*GiB))
                    log("{\"rechecked_bytes\":"+std::to_string(count)+"}");
            });
            log("{\"released_verified_bytes\":"+std::to_string(count)+"}");
            io(!fsync(out.fd),"report");
            return;
        }
        struct statfs fs{};
        io(!fstatfs(root.f.fd,&fs),"volume space");
        U free=U(fs.f_bavail)*fs.f_bsize;
        need(free>(mode=="smoke"?256*MiB:mode=="short"?12*GiB:mode=="full"?150*GiB:72*GiB),
             "insufficient free space");
        std::string run="Run-"+uuid();
        auto work=root.sub(run,true);
        log("{\"run\":\""+run+"\",\"marker\":true}");
        unsigned series=0;
        auto test=[&](const char* name,U size,bool project,unsigned passes,bool edit,bool keep) {
            guard(root);
            auto dir=work.sub(name,true);
            log("{\"case\":\""+std::string(name)+"\"}");
            Bench bench([&](auto& message){log(message);},[&](){guard(root);},1753+31*series++);
            auto result=bench.exercise(dir,size,project,passes,edit);
            guard(root);
            if(!keep){
                Bench::release(dir,result);
                need(work.sub(name).id==dir.id,"case swapped");
                dir.f.finish();
                io(!unlinkat(work.f.fd,name,AT_REMOVEDIR),"empty case");
            }
            log("{\"passed\":\""+std::string(name)+"\"}");
        };
        test("control",64*MiB,false,1,true,false);
        if(mode=="smoke" || mode=="full")
            test("mini",64*MiB,true,1,true,false);
        if(mode=="full" || mode=="short"){
            test("one",GiB,false,mode=="short"?3:1,false,false);
            test("two",2*GiB,false,mode=="short"?3:1,false,false);
            test("before4",3800*MiB,false,mode=="short"?3:1,false,false);
        }
        if(mode=="full" || mode=="single")test("large",64*GiB,false,1,true,true);
        if(mode=="full" || mode=="project")test("engineering",64*GiB,true,1,true,true);
        guard(root);
        log("{\"verified\":true}");
        io(fsync(out.fd)==0,"report");
    }
};
bool run(Plan& job){
    @autoreleasepool {
        NSApplication *app=[NSApplication sharedApplication];
        launchAccessory(app);
        NSURL *scope=nil;
        bool scoped=false;
        job.log("{\"checking_access\":true}");
        int error=checkAccess(app,job.path);
        if(error==EACCES || error==EPERM){
            job.log("{\"access_dialog\":true}");
            NSOpenPanel *panel=[NSOpenPanel openPanel];
            const bool releasing=job.mode.starts_with("release-");
            panel.title=releasing?@"Disk Bridge · 核验并清理测试样本":@"Disk Bridge · 应用保存测试";
            panel.prompt=@"验证此测试目录";
            panel.message=releasing?@"只选择本次临时测试入口。逐个核对样本后，仅移除与本轮清单完全匹配的测试文件。":
                @"只选择本次 Disk Bridge 临时目录。仅在其中新建合成数据，验证写入、保存与读回。";
            panel.canChooseFiles=NO;
            panel.canChooseDirectories=YES;
            panel.canCreateDirectories=NO;
            panel.allowsMultipleSelection=NO;
            panel.directoryURL=[NSURL fileURLWithPath:[NSString stringWithUTF8String:job.path.c_str()] isDirectory:YES];
            [app activate];
            if(panel.runModal!=NSModalResponseOK)return false;
            scope=panel.URL;
            if(!scope || !scope.fileURL || job.path!=scope.fileSystemRepresentation)return false;
            scoped=[scope startAccessingSecurityScopedResource];
        }else if(error){
            job.log("{\"failure\":\"cannot open test directory\"}");
            return false;
        }
        [app hide:nil];
        auto activity=[NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated
                                     reason:@"Disk Bridge 测试目录读写与校验"];
        std::atomic<bool> passed=false;
        std::thread worker([&]{
            try{
                job.execute();
                passed=true;
            }catch(const std::exception& e){
                std::string message=e.what();
                for(char& c:message)if(c=='"' || c=='\\' || uint8_t(c)<32)c=' ';
                job.log("{\"failure\":\""+message+"\"}");
            }
            job.done=true;
        });
        while(!job.done)pump(app);
        worker.join();
        [NSProcessInfo.processInfo endActivity:activity];
        if(scoped)[scope stopAccessingSecurityScopedResource];
        return passed;
    }
}
}
#ifdef DISKBRIDGE_RAM_PROFILE
int profileImage(const char*);
#endif
int main(int argc,char** argv)try{
#ifdef DISKBRIDGE_RAM_PROFILE
    if(argc==3 && std::string_view(argv[1])=="--ram-profile" && getuid() && getuid()==geteuid()){
        umask(077);
        return profileImage(argv[2]);
    }
#endif
    if(argc!=5 || !getuid() || geteuid()!=getuid())return 64;
    umask(077);
    Plan job(argv);
    bool ok=run(job);
    job.log(ok?"{\"done\":true}":"{\"done\":false}");
    job.out.finish();
    return ok?0:1;
}catch(const std::exception& e){
    std::cerr<<e.what()<<"\n";
    return 1;
}
