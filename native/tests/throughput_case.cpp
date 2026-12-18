// SPDX-License-Identifier: MIT
// Benchmark for the core on a fresh private clone only. Never accepts a device.
#include "channel.hpp"
#include "ledger.hpp"
#include "writer.hpp"
#include "test_device.hpp"
#include <filesystem>
#include <chrono>
#include <atomic>
#include <sys/clonefile.h>
using namespace db;
namespace path=std::filesystem;
using Clock=std::chrono::steady_clock;
struct Workspace {
    std::string temp;
    Workspace():temp((path::temp_directory_path()/"db-local-XXXXXX").string()) {
        CHECK(mkdtemp(temp.data()));
    }
    ~Workspace(){path::remove_all(temp);}
};
struct Scratch:Media {
    int fd;
    U64 length=0;
    std::atomic<U64> reads{0};
    Scratch(const char* input,const std::string& folder) {
        Image source(input);
        length=source.capacity();
        auto to=path::path(folder)/"speed.img";
        CHECK(!fclonefileat(source.fd,AT_FDCWD,to.c_str(),0));
        // Keep even a read-only source immutable. Set permissions only on
        // the new private clone, after checking it has a different inode.
        int clone=open(to.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        struct stat info{},original{},opened{};
        CHECK(clone>=0 && !fstat(source.fd,&original) && !fstat(clone,&info));
        CHECK(S_ISREG(info.st_mode) && info.st_nlink==1 && info.st_dev==original.st_dev &&
              info.st_ino!=original.st_ino && !fchmod(clone,0600));
        fd=open(to.c_str(),O_RDWR|O_NOFOLLOW|O_CLOEXEC);
        CHECK(fd>=0 && !fstat(fd,&opened) && opened.st_dev==info.st_dev &&
              opened.st_ino==info.st_ino && !close(clone));
        CHECK(fcntl(fd,F_NOCACHE,1)==0);
    }
    U64 capacity()const override{return length;}
    void read(U64 at,Out dest)override{
        CHECK(within(length,at,dest.size()));
        ++reads;
        CHECK(pread(fd,dest.data(),dest.size(),off_t(at))==ssize_t(dest.size()));
    }
    void write(U64 at,View bytes)override{
        CHECK(within(length,at,bytes.size()));
        CHECK(pwrite(fd,bytes.data(),bytes.size(),off_t(at))==ssize_t(bytes.size()));
    }
    void sync()override{CHECK(!fcntl(fd,F_FULLFSYNC));}
    ~Scratch(){close(fd);}
};
double elapsed(Clock::time_point t){return std::chrono::duration<double>(Clock::now()-t).count();}
int main(int argc,char** argv) try{
    CHECK(argc==5 || argc==6);
    unsigned neighbours=argc==6?unsigned(std::stoul(argv[5])):0;
    CHECK(neighbours<=4096);
    U64 length=std::stoull(argv[2])*1024*1024;
    U64 step=std::stoull(argv[3])*1024;
    unsigned threads=unsigned(std::stoul(argv[4]));
    CHECK(step>=4096 && step<=16*1024*1024 && length>=step && length<=1024*1024*1024 && !(length%step));
    Workspace tmp;
    Scratch image(argv[1],tmp.temp);
    Bytes src(length),dst(length,0xff);
    arc4random_buf(src.data(),src.size());
    auto mb=double(length)*1.e-6;
    std::cout<<"Private image, "<<mb<<" MB, requests "<<step<<" B, workers "<<threads<<", neighbours "<<neighbours<<std::endl;
    auto initial=Inspector(image).flags;
    U64 ref=0;
    for(bool existing:{false,true}){
    {
        Channel device(image,threads);
        Ledger journal(tmp.temp,device);journal.recover();
        Writer writer(device,journal);writer.start();
        if(!existing)for(unsigned i=0;i<neighbours;++i)
            writer.create(writer.root(),decode("z-original-"+std::to_string(i)+".txt"),false);
        if(existing){
            auto& fs=writer.fs();
            CHECK(fs.lookup(fs.open(writer.root()),u"private-benchmark.bin").ref==ref);
            arc4random_buf(src.data(),src.size());
        }
        writer.sync();
        auto before=device.metrics();
        U64 reads=image.reads;
        auto t=Clock::now();
        if(!existing)ref=writer.create(writer.root(),u"private-benchmark.bin",false);
        for(U64 at=0;at<length;at+=step)writer.write(ref,at,slice(src,at,step));
        writer.sync();
        auto stats=device.metrics();
        std::cout<<(existing?"Overwrite":"Create")<<" including sync "<<mb/elapsed(t)<<" MB/s, device queue wait "<<(stats.waitNanos-before.waitNanos)*1e-6
                 <<" ms, data "<<stats.streamed<<" B, journaled "<<stats.stored-before.stored<<" B, requests "
                 <<stats.writes-before.writes<<", device reads "<<image.reads.load()-reads<<", barriers "<<stats.barriers-before.barriers<<std::endl;
        t=Clock::now();
        writer.finish();
        std::cout<<"Full close verification "<<elapsed(t)<<" s"<<std::endl;
    }
    {
        Channel device(image,threads);
        Inspector reader(device);
        auto record=reader.open(ref);
        auto t=Clock::now();
        for(U64 at=0;at<length;at+=step)CHECK(reader.readFile(record,at,spanOut(dst,at,step))==step);
        auto stats=device.metrics();
        std::cout<<"Read "<<mb/elapsed(t)<<" MB/s, queue wait "<<stats.waitNanos*1e-6
                 <<" ms, prefetched "<<stats.speculative<<", served "<<stats.hits<<" B"<<std::endl;
        CHECK(src==dst && reader.flags==initial && !reader.dirty());
    }
    }
    std::cout<<"Private image byte comparison OK"<<std::endl;
}catch(const Fault& e){std::cerr<<e.what()<<" errno "<<e.number<<std::endl;return 1;}
