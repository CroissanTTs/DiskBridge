// SPDX-License-Identifier: MIT
#include "ledger.hpp"
#include "writer.hpp"
#include "test_device.hpp"
#include <filesystem>
#include <sys/wait.h>
using namespace db;
namespace path=std::filesystem;

// Only the isolated image and the private journal directory created by
// this test process can be mutated. The image supplied by a caller is read only.
struct PrivateImage final:Media{
    int handle=-1;
    U64 length;
    int abandon=-1;
    int events=0;
    bool torn=false;
    explicit PrivateImage(const path::path& temp,Image& source):length(source.capacity()){
        CHECK(length<=1024*1024*1024 && length>=16*1024*1024);
        auto file=temp/"state.ntfs";
        handle=open(file.c_str(),O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
        CHECK(handle>=0 && !ftruncate(handle,off_t(length)));
        for(U64 at=0;at<length;) {
            U64 n=std::min<U64>(length-at,1024*1024);
            auto block=source.get(at,n);
            if(std::any_of(block.begin(),block.end(),[](auto b){return b!=0;}))write(at,block);
            at+=n;
        }
        sync();
        events=0;
    }
    ~PrivateImage()override{close(handle);}
    U64 capacity() const override{return length;}
    void read(U64 at,Out b)override {
        CHECK(within(length,at,b.size()) && pread(handle,b.data(),b.size(),off_t(at))==ssize_t(b.size()));
    }
    void write(U64 at,View b)override{
        CHECK(within(length,at,b.size()) && b.size()>=512);
        // A single batched write may contain many journal pages. Exercise a
        // torn first sector at every page boundary, including inside the batch.
        if(abandon>=0)for(size_t offset=0;offset<b.size();offset+=4096){
            if(abandon!=events++)continue;
            size_t prefix=offset+(torn?std::min<size_t>(512,b.size()-offset):0);
            if(prefix)CHECK(pwrite(handle,b.data(),prefix,off_t(at))==ssize_t(prefix));
            _exit(71);
        }
        CHECK(pwrite(handle,b.data(),b.size(),off_t(at))==ssize_t(b.size()));
    }
    void sync()override{
        if(abandon==events++)_exit(71);
        CHECK(fsync(handle)==0);
    }
};

struct Folder{
    std::string temp;
    Folder():temp((path::temp_directory_path()/"db-interruption-XXXXXX").string()){
        CHECK(mkdtemp(temp.data()));
    }
    ~Folder(){path::remove_all(temp);}
};

template<class Code>int process(Code fn){
    pid_t child=fork();
    CHECK(child>=0);
    if(!child){
        try{fn();_exit(0);}
        catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<std::endl;_exit(9);}
    }
    int rc=0;
    CHECK(waitpid(child,&rc,0)==child && WIFEXITED(rc));
    return WEXITSTATUS(rc);
}

int main(int argc,char** argv){
    CHECK(argc==2);
    Image original(argv[1]);
    unsigned interrupted=0,repeated=0;
    constexpr int maxPoints=64;
    for(int point=0;point<maxPoints;++point) {
        Folder f;
        PrivateImage disk(f.temp,original);
        int status=process([&]{
            Ledger log(f.temp,disk);log.recover();Writer v(disk,log);v.start();
            auto item=v.create(v.root(),u"stable.bin",false);
            v.write(item,0,Bytes(50000,0x38));
            v.sync();
            disk.events=0;disk.abandon=point;disk.torn=true;
            v.write(item,0,Bytes(50000,0x52));
            v.move(v.root(),u"stable.bin",item,v.root(),u"renamed.bin",0);
            v.sync();
            _exit(72);
        });
        CHECK(status==71 || status==72);
        if(status==71)++interrupted;
        if(status==71 && point>=2 && point%3==0) {
            int partial=process([&]{
                Ledger log(f.temp,disk);
                disk.abandon=0;disk.torn=true;
                log.recover();
            });
            CHECK(partial==71);
            ++repeated;
        }
        auto prior=disk.events;
        CHECK(Ledger::review(f.temp,disk));
        CHECK(prior==disk.events);
        int restored=process([&]{
            Ledger log(f.temp,disk);
            auto receipt=log.recover();
            CHECK(receipt.adoptDirty);
            Writer v(disk,log);v.start();
            auto r=v.fs().open(v.root());
            bool changed=status==72;
            auto file=v.fs().lookup(r,changed?u"renamed.bin":u"stable.bin");
            auto object=v.fs().open(file.ref);
            CHECK(v.fs().get(object.need(dataType))==Bytes(50000,changed?0x52:0x38));
            REJECT(ENOENT,v.fs().lookup(r,changed?u"stable.bin":u"renamed.bin"));
            v.finish();
            CHECK(!log.hasHistory());
        });
        CHECK(!restored);
        Inspector live(disk);
        CHECK(!live.flags);
        audit(live);
        if(status==72)break;
    }
    CHECK(interrupted>=10 && interrupted<maxPoints && repeated>=3);
    std::cout<<interrupted<<" child process crashes, "<<repeated<<" interrupted rollbacks and one committed restart OK\n";
}
