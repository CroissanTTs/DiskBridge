// SPDX-License-Identifier: MIT
// Opt-in calibration only. A prepared temporary image and a real kernel
// mount exercise backpressure and acknowledgements. Never score as SSD I/O.
#include "KernelMount.hpp"
#include "wide_io.hpp"
#include <chrono>
#include <mutex>

namespace profile {
using namespace direct;
using Clock=std::chrono::steady_clock;
struct Link:Disc {
    using Disc::Disc;
    std::mutex mutex;
    Clock::time_point until{};
    DBDevice real{};
    DBDevice model(){
        real=callbacks(true);
        auto io=real;
        io.write=[](void* p,uint64_t offset,const uint8_t* data,size_t length){
            auto& link=*static_cast<Link*>(static_cast<Disc*>(p));
            if(length>=65536){
                Clock::time_point deadline;
                {
                    std::lock_guard lock(link.mutex);
                    deadline=link.until=std::max(Clock::now(),link.until)+
                        std::chrono::nanoseconds(length*1000/900);
                }
                std::this_thread::sleep_until(deadline);
            }
            return link.real.write(p,offset,data,length);
        };
        io.flush=[](void* p){
            auto& link=*static_cast<Disc*>(p);
            if(!link.admitted)return EROFS;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            ++link.barriers;
            return fcntl(link.fd,F_FULLFSYNC)?EIO:0;
        };
        return io;
    }
};

int run(std::string dir){
    char real[PATH_MAX];
    require(getuid() && geteuid()==getuid() && realpath(dir.c_str(),real) && dir==real &&
            dir.starts_with("/private/tmp/db41-") && dir.find("/Source/Temp/queue-")!=dir.npos &&
            privateDirectory(dir.c_str()),"private test folder");
    struct statfs fs{};
    require(!statfs(real,&fs) && !strcmp(fs.f_fstypename,"apfs") && (fs.f_flags&MNT_LOCAL) &&
            dir.starts_with(std::string(fs.f_mntonname)+"/Temp/queue-") &&
            uint64_t(fs.f_blocks)*fs.f_bsize<=2*dbbench::GiB && uint64_t(fs.f_bavail)*fs.f_bsize>1024*dbbench::MiB,
            "temporary volume required");
    const auto point=dir+"/Test",folder=dir+"/Journal";
    require(privateDirectory(point.c_str()) && privateDirectory(folder.c_str()),"private mount");
    auto log=dir+"/report";
    OwnedFD report(open(log.c_str(),O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL|O_WRONLY,0600));
    require(report.fd>=0 && dup2(report.fd,1)==1 && dup2(report.fd,2)==2,"log");
    OwnedFD fd(open((dir+"/local.img").c_str(),O_RDWR|O_EXLOCK|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK));
    struct stat st{},mp{};
    require(fd.fd>=0 && !fstat(fd.fd,&st) && S_ISREG(st.st_mode) && st.st_size==10ll<<30 &&
            st.st_nlink==1 && st.st_uid==getuid() && !(st.st_mode&0077) &&
            !lstat(point.c_str(),&mp) && mp.st_dev==st.st_dev,"isolated regular image");
    Link disk(fd.fd,st.st_size,512);
    auto before=probe(disk,folder);
    require(!before.recover && before.label=="DBProof","wrong test fixture");
    disk.admitted=true;
    auto io=disk.model();
    auto v=openVolume(io,before.token,folder.c_str());
    LocalExport local;
    local.v=v.get();
    require(!db_state(v.get(),&local.info) && local.info.writable,"not a writable fixture");
    KernelMount service(local,point,uint32_t(mp.st_dev),mp.st_ino);
    service.mount(false);
    std::exception_ptr fault;
    try{
        dbbench::Folder root(open(point.c_str(),O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
        auto live=[&]{require(service.status()==Mounted::active && service.alive(),"lost local service");};
        auto logLine=[](const std::string& row){
            std::cout<<row<<std::endl;
            // This is a stalled-client regression check, never a speed score.
            constexpr std::string_view field="\"max_io_ns\":";
            if(auto i=row.find(field);i!=row.npos)
                require(std::stoull(row.substr(i+field.size()))<2'000'000'000,"kernel I/O pause");
        };
        auto collection=root.sub("Queue",true);
        dbbench::Bench b(logLine,live,2821);
        auto files=b.exercise(collection,288*dbbench::MiB,false,2,false);
        dbbench::Bench::release(collection,files);
    }catch(...){fault=std::current_exception();}
    require(service.unmount(),"busy test fixture");
    service.finish();
    if(fault)std::rethrow_exception(fault);
    require(!service.uncertain() && local.totalConfirmed && local.largestGroup<=local_ntfs::maxMountedWrites,"reply lost");
    std::cout<<"PASS RAM transport only, groups "<<local.completedGroups<<" writes "<<local.totalConfirmed
             <<" largest "<<local.largestGroup<<" device barriers "<<disk.barriers.load()<<std::endl;
    return 0;
}
}
int profileImage(const char* path){return profile::run(path);}
