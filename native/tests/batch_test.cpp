// SPDX-License-Identifier: MIT
#include "stage.hpp"
#include "check.hpp"
#include <iostream>
using namespace db;
namespace {
constexpr U64 MiB=1024*1024;
struct Disk:Media {
    Bytes content;
    int reads=0,writes=0,barriers=0,until=-1;
    bool valid=false,failWrite=false;
    explicit Disk(size_t amount):content(amount,0x41){}
    U64 capacity()const override{return content.size();}
    void read(U64 at,Out result) override {
        ++reads;if (capacity()==32*MiB) CHECK(result.size()<=MiB);
        if(until==0) fail(EIO,"read interruption");
        if(until>0)--until;
        copyIn(result,0,slice(content,at,result.size()));
    }
    void write(U64 at,View data) override {
        CHECK(valid && data.size()<=MiB);
        ++writes;
        if(failWrite) {
            copyIn(content,at,data.first(512));
            fail(EIO,"simulated interrupted write");
        }
        copyIn(content,at,data);
    }
    void sync() override {++barriers;}
};
struct Protection:Witness {
    Disk& disk;
    unsigned prepared=0,recorded=0;
    explicit Protection(Disk& d):disk(d){}
    void prepare(const Pages& pages,const Receipts& fresh,const Releases&)override{
        CHECK(!disk.valid && !pages.empty() && fresh.empty());
        CHECK(disk.barriers==2*int(prepared)+1);
        for(auto& [at,patch]:pages)
            CHECK(same(slice(disk.content,at,pageBytes),patch.before));
        disk.valid=true;
        ++prepared;
    }
    void confirm()override{
        CHECK(disk.valid && disk.barriers==2*int(prepared));
        disk.valid=false;
        ++recorded;
    }
};
void projectWrites(){
    for(U64 pages=2;pages<=7;++pages){
        for(U64 extra:{U64(0),U64(17)}){
            Disk disk(24*pageBytes);
            Protection log(disk);
            Stage tx(disk,log);
            auto snapshot=disk.content;
            Bytes data(pages*pageBytes-extra,0x83);
            copyIn(snapshot,2*pageBytes,data);
            tx.start();
            tx.write(2*pageBytes,data);
            tx.accept();
            CHECK(tx.pageCount()==pages && disk.reads==1);
            tx.flush();
            CHECK(snapshot==disk.content && disk.writes==1 && disk.barriers==2);
            CHECK(log.recorded==1 && !tx.changed());
        }
    }
    for(U64 offset:{U64(1),U64(511),pageBytes-1}){
        Disk disk(24*pageBytes);
        Protection log(disk);
        Stage tx(disk,log);
        auto oracle=disk.content;
        const auto at=2*pageBytes+offset;
        Bytes data(4*pageBytes+3,0x6A);
        copyIn(oracle,at,data);
        tx.start();
        tx.write(at,data);
        tx.accept();
        CHECK(disk.reads==1 && tx.pageCount()==ceilDiv(offset+data.size(),pageBytes));
        tx.flush();
        CHECK(disk.writes==1 && disk.barriers==2 && oracle==disk.content);
    }
    Disk disk(16*pageBytes);
    Protection log(disk);
    Stage tx(disk,log);
    // Existing changes in the middle of the range cannot be lost, even
    // if the new edit is cancelled or the trailing read fails.
    tx.start();tx.write(5*pageBytes+8,Bytes(8,0xAF));tx.accept();
    const auto before=tx.get(0,disk.capacity());
    tx.start();tx.write(2*pageBytes,Bytes(6*pageBytes+17,0xCC));tx.cancel();
    CHECK(tx.get(0,disk.capacity())==before && tx.pageCount()==1);
    tx.start();
    disk.until=1;
    REJECT(EIO,tx.write(2*pageBytes,Bytes(6*pageBytes+17,0xDD)));
    disk.until=-1;
    tx.cancel();
    CHECK(tx.get(0,disk.capacity())==before && tx.pageCount()==1);
    tx.start();
    tx.write(2*pageBytes,Bytes(6*pageBytes+17,0xEE));
    tx.accept();
    disk.failWrite=true;
    REJECT(EIO,tx.flush());
    CHECK(log.prepared==1 && !log.recorded && disk.writes==1 && tx.failed());
}
void cachedBoundary(){
    struct Watched final:Disk{
        using Disk::Disk;
        U64 pinned=hole;
        void read(U64 at,Out bytes)override{
            CHECK(bytes.size()<=MiB);
            CHECK(pinned==hole || at>=pinned+pageBytes || at+bytes.size()<=pinned);
            Disk::read(at,bytes);
        }
    } disk(3*MiB);
    Protection log(disk);
    Stage tx(disk,log);
    const auto cached=79*pageBytes;
    auto oracle=disk.content;
    tx.start();
    CHECK(tx.get(cached,pageBytes)==Bytes(pageBytes,0x41));
    disk.pinned=cached;
    Bytes data(2*MiB+31);
    for(size_t i=0;i<data.size();++i)data[i]=std::uint8_t(i*7+i/251);
    copyIn(oracle,pageBytes-1,data);
    tx.write(pageBytes-1,data);
    tx.accept();
    CHECK(tx.pageCount()==514 && disk.reads==4);
    tx.flush();
    CHECK(oracle==disk.content && disk.writes==3 && disk.barriers==2);
    CHECK(!tx.changed() && log.recorded==1);

    Disk shortDisk(3*pageBytes+512);
    Protection shortLog(shortDisk);
    Stage partial(shortDisk,shortLog);
    const auto original=shortDisk.content;
    partial.start();
    REJECT(EFBIG,partial.write(2*pageBytes+1,Bytes(pageBytes,0x64)));
    partial.cancel();
    CHECK(!partial.changed() && !shortDisk.writes && !shortLog.prepared);
    CHECK(shortDisk.content==original && !shortDisk.barriers);
}
void boundaries(){
 Disk disk(4*MiB);Protection log(disk);Stage tx(disk,log);
 const U64 start=pageBytes*13;
 auto oracle=disk.content;
 tx.start();
 tx.write(start,Bytes(11,55));
 tx.write(start+pageBytes*50,Bytes(14,90));
 copyIn(oracle,start,Bytes(11,55));copyIn(oracle,start+pageBytes*50,Bytes(14,90));
 tx.accept();
 tx.start();
 tx.write(4095,Bytes(2*MiB+371,53));
 tx.write(start+1,Bytes(35,72));
 CHECK(tx.get(start+1,35)==Bytes(35,72));
 tx.cancel();
 CHECK(tx.pageCount()==2 && tx.get(0,4*MiB)==oracle);
 tx.start();
 disk.until=1;
 REJECT(EIO,tx.write(2*pageBytes,Bytes(3*MiB,32)));
 tx.cancel();disk.until=-1;
 CHECK(tx.pageCount()==2 && tx.get(0,4*MiB)==oracle);
 tx.start();
 const Bytes middle(2*MiB+4231,0x57);
 tx.write(pageBytes-7,middle);
 copyIn(oracle,pageBytes-7,middle);
 tx.accept();
 CHECK(tx.get(0,4*MiB)==oracle);
 tx.flush(); CHECK(oracle==disk.content && log.recorded==1);
 tx.start();tx.write(0,Bytes(MiB,0x37));tx.accept();
 disk.failWrite=true;REJECT(EIO,tx.flush());
 CHECK(tx.failed() && log.prepared==2 && log.recorded==1);
}
}
int main(){
 projectWrites();
 cachedBoundary();
 boundaries();
 Disk disk(32*MiB);Protection log(disk);Stage tx(disk,log);
 constexpr U64 interval=256*1024;
 for(U64 at=0;at<disk.capacity();at+=interval){
   if(tx.due())tx.flush();
   tx.start();tx.write(at,Bytes(interval,uint8_t(at/interval)));tx.accept();
 }
 tx.flush();
 for(U64 at=0;at<disk.capacity();at+=interval)
    CHECK(same(slice(disk.content,at,interval),Bytes(interval,uint8_t(at/interval))));
 CHECK(log.prepared==8 && log.recorded==8 && disk.barriers==16);
 std::cout<<"32 MiB overwrite, calls to backing media: "<<disk.reads<<" reads, "<<disk.writes<<" writes, "<<log.prepared<<" journal frames, "<<disk.barriers<<" barriers"<<std::endl;
 if(disk.reads>128 || disk.writes>32){std::cerr<<"observed per-page instead of range I/O\n";return 2;}
 return 0;
}
