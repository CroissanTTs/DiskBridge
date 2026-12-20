// SPDX-License-Identifier: MIT
// Opt-in local macOS kernel mount test. Only a private NTFS image is accepted.
#include "check.hpp"
#if __has_include("KernelMount.hpp")
#include "KernelMount.hpp"
using namespace direct;
int main(int argc,char **argv) try{
    CHECK(argc==2 && getuid()!=0 && getuid()==geteuid());
    std::string dir=argv[1];
    auto path=dir+"/Test";
    CHECK(dir.starts_with("/private/tmp/") && privateDirectory(dir.c_str()) && privateDirectory(path.c_str()));
    CHECK(privateDirectory((dir+"/Journal").c_str()));
    OwnedFD file(open((dir+"/local.img").c_str(),O_CLOEXEC|O_NOFOLLOW|O_RDWR|O_EXLOCK|O_NONBLOCK));
    struct stat st{};
    CHECK(file.fd>=0 && !fstat(file.fd,&st) && S_ISREG(st.st_mode) && st.st_uid==getuid() &&
          st.st_nlink==1 && st.st_size==(10ll<<30) && !(st.st_mode&0077));
    bool interactive=dir.find("/Source/Temp/busy-")!=std::string::npos;
    if(interactive){
        auto report=dir+"/result";
        int log=open(report.c_str(),O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW|O_WRONLY,0600);
        CHECK(log>=0 && dup2(log,1)==1 && dup2(log,2)==2);
        close(log);
    }
    Disc disk(file.fd,st.st_size,512);
    const auto proof=probe(disk,dir+"/Journal");
    CHECK(proof.label=="DBProof" && !proof.recover);
    auto io=disk.callbacks(true);
    io.flush=[](void *p){return fcntl(static_cast<Disc*>(p)->fd,F_FULLFSYNC)?EIO:0;};
    disk.admitted=true;
    auto vol=openVolume(io,proof.token,(dir+"/Journal").c_str());
    LocalExport exportVolume;
    exportVolume.v=vol.get();
    CHECK(!db_state(vol.get(),&exportVolume.info) && exportVolume.info.writable);
    struct stat entry{};
    CHECK(!lstat(path.c_str(),&entry));
    KernelMount session(exportVolume,path,uint32_t(st.st_dev),entry.st_ino);
    uint64_t stamp=123;
    CHECK(session.status(&stamp)==Mounted::absent && !stamp);
    session.mount(false);
    CHECK(session.status(&stamp)==Mounted::active && stamp);
    std::cout<<"PASS kernel verified private NFSv3 endpoint, nosuid nodev noexec"<<std::endl;
    {
        OwnedFD root(open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
        if(root.fd<0){
            std::cerr<<"Root access unavailable, skipped occupied mount test: "<<strerror(errno)<<"\n";
        }else{
            struct statfs opened{};
            CHECK(!fstatfs(root.fd,&opened) && !std::memcmp(&opened.f_fsid,&stamp,sizeof(stamp)));
            OwnedFD f(openat(root.fd,"sample.txt",O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600));
            if(f.fd>=0){
                std::array<char,16384> msg{},back{};
                arc4random_buf(msg.data(),msg.size());
                CHECK(write(f.fd,msg.data(),msg.size())==ssize_t(msg.size()) && !fsync(f.fd));
                const char* refusal=nullptr;
                CHECK(!session.unmount(&refusal) && session.status()==Mounted::active && session.alive());
                CHECK(refusal && (std::string_view(refusal)=="in-use" || std::string_view(refusal)=="unknown"));
                std::cout<<"PASS busy volume still served after normal eject was refused"<<std::endl;
                CHECK(pread(f.fd,back.data(),back.size(),0)==ssize_t(back.size()) && back==msg);
                arc4random_buf(msg.data(),msg.size());
                CHECK(pwrite(f.fd,msg.data(),msg.size(),0)==ssize_t(msg.size()) && !fsync(f.fd));
                CHECK(!fcntl(f.fd,F_FULLFSYNC) && pread(f.fd,back.data(),back.size(),0)==ssize_t(back.size()) && back==msg);
                std::cout<<"PASS client write, fsync and readback"<<std::endl;
            }else std::cerr<<"Network file access unavailable, skipped save: "<<strerror(errno)<<"\n";
        }
    }
    if(getenv("DB_DIRECT_HOLD_IMAGE")){std::cout<<path<<std::endl;std::string line;std::getline(std::cin,line);}
    CHECK(session.unmount());
    CHECK(session.status()==Mounted::absent);
    session.finish();
    CHECK(!session.uncertain());
    CHECK(privateDirectory(path.c_str()));
    std::cout<<"PASS normal unmount, flush and verification"<<std::endl;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
#else
int main(){std::cerr<<"FAIL no managed local kernel mount\n";return 1;}
#endif
