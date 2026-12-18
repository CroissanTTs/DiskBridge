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
