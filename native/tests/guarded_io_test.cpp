// SPDX-License-Identifier: MIT
// Exercise a payload-bearing metadata commit. Prove that every
// worker finishes before the second barrier, even on a partial write.
#include "channel.hpp"
#include "stage.hpp"
#include "check.hpp"
#include <atomic>
#include <condition_variable>
#include <mutex>
using namespace db;
namespace {
constexpr U64 payloadAt=1ull<<20;
constexpr unsigned count=6;
constexpr U64 key(unsigned i){return (i*5+4)*pageBytes;}
struct Disk final:Media {
    Bytes bytes=Bytes(3*payloadAt,0x41);
    std::atomic<bool> protectedNow{},early{},concurrent{};
    std::atomic<unsigned> active{},barriers{},patches{};
    std::mutex m;
    std::condition_variable go;
    unsigned failAt=count;
    U64 capacity() const override{return bytes.size();}
    void read(U64 pos,Out dest)override {
        CHECK(!barriers && pos<payloadAt && dest.size()==pageBytes);
        copyIn(dest,0,slice(bytes,pos,dest.size()));
    }
    void write(U64 pos,View data)override {
        if(pos==payloadAt){
            CHECK(!barriers && !protectedNow && data.size()==payloadAt);
            copyIn(bytes,pos,data);
            return;
        }
        if(!protectedNow || barriers!=1)early=true;
        CHECK(data.size()==pageBytes && !(pos%pageBytes) && pos<payloadAt);
        ++patches;
        {
            std::unique_lock lock(m);
            if(++active>1)concurrent=true;
            go.notify_all();
            if(!concurrent)go.wait_for(lock,std::chrono::milliseconds(80),[&]{return concurrent.load();});
        }
        const bool damage=failAt<count && pos==key(failAt);
        copyIn(bytes,pos,damage?data.first(512):data);
        --active;
        if(damage)fail(EIO,"interrupted publication");
    }
    void sync()override {
        CHECK(!active && barriers<2);
        if(!barriers)CHECK(!protectedNow && !patches && bytes[payloadAt]==0x09);
        else CHECK(protectedNow && patches==count);
        ++barriers;
    }
};
struct Journal final:Witness {
    Disk& disk;
    Pages undo;
    bool done=false;
    explicit Journal(Disk& d):disk(d){}
    void prepare(const Pages& changes,const Receipts& fresh,const Releases&)override {
        CHECK(disk.barriers==1 && fresh.size()==1 && changes.size()==count);
        for(auto& [at,p]:changes)CHECK(same(p.before,slice(disk.bytes,at,pageBytes)));
        undo=changes;
        disk.protectedNow=true;
    }
    void confirm()override{
        CHECK(!disk.active && disk.barriers==2 && !disk.early);
        done=true;
    }
};
void invalid(){
    Disk disk;
    Channel pipe(disk,3,true);
    Bytes bytes(pageBytes,4);
    std::array<Media::ProtectedPage,2> pages{{{0,bytes},{0,bytes}}};
    REJECT(EINVAL,pipe.writeProtected(pages));
    pages[1]={1,bytes};
    REJECT(EINVAL,pipe.writeProtected(pages));
    pages[1]={pageBytes+1,bytes};
    REJECT(EINVAL,pipe.writeProtected(pages));
    pages[1]={disk.capacity(),bytes};
    REJECT(EINVAL,pipe.writeProtected(pages));
    pages[1]={pageBytes,View(bytes).first(512)};
    REJECT(EINVAL,pipe.writeProtected(pages));
    CHECK(!pipe.failed() && !disk.patches && !disk.barriers && pipe.metrics().writes==0);
}
void run(unsigned failure){
    Disk disk;
    disk.failAt=failure;
    Channel pipe(disk,4,true);
    Journal journal(disk);
    Stage edit(pipe,journal);
    edit.start();
    for(unsigned i=0;i<count;++i)edit.write(key(i),Bytes(pageBytes,uint8_t(6+i)));
    edit.fresh(payloadAt,Bytes(payloadAt,0x09));
    edit.accept();
    if(failure<count){
        REJECT(EIO,edit.flush());
        CHECK(!disk.active && !journal.done && edit.failed() && pipe.failed() && disk.barriers==1);
        REJECT(EIO,edit.flush());
        for(auto& [base,p]:journal.undo){
            for(size_t j=0;j<pageBytes;j+=512){
                auto part=slice(disk.bytes,base+j,512);
                CHECK(same(part,slice(p.before,j,512)) || same(part,slice(p.after,j,512)));
            }
        }
    }else{
        edit.flush();
        CHECK(disk.concurrent && !disk.active && journal.done && edit.ready());
        auto m=pipe.metrics();
        CHECK(m.barriers==2 && m.stored==count*pageBytes && m.streamed==payloadAt && m.writes==count+1);
        for(unsigned i=0;i<count;++i)CHECK(same(slice(disk.bytes,key(i),pageBytes),Bytes(pageBytes,uint8_t(6+i))));
    }
    CHECK(!disk.early);
}
}
int main(){
    invalid();
    run(count);
    for(unsigned i=0;i<count;++i)run(i);
    std::cout<<"PASS ordered payload, journal, concurrent protected pages, joined errors and final barrier\n";
}
