// SPDX-License-Identifier: MIT
// Verify before-images, bounded sharing and all invalidation points for
// physical reads during a single owner edit.
#include "stage.hpp"
#include "check.hpp"
using namespace db;
namespace {
struct Memory final:Media {
    Bytes items=Bytes(48*pageBytes+512,0x51);
    unsigned reads=0;
    bool interrupt=false,poison=false;
    bool failed()const override{return poison;}
    U64 capacity() const override{return items.size();}
    void read(U64 offset,Out target) override{
        ++reads;
        CHECK(within(capacity(),offset,target.size()));
        if(interrupt){
            target.front()=0xAB;
            fail(EIO,"partial read");
        }
        copyIn(target,0,slice(items,offset,target.size()));
    }
    void write(U64 offset,View data)override{copyIn(items,offset,data);}
    void sync()override{}
};
struct Guard final:Witness {
    Memory& mem;
    unsigned prepared=0,confirmed=0;
    explicit Guard(Memory& raw):mem(raw){}
    void prepare(const Pages& saved,const Receipts&,const Releases&) override{
        for(auto& [base,p]:saved)CHECK(same(p.before,slice(mem.items,base,pageBytes)));
        ++prepared;
    }
    void confirm()override{++confirmed;}
};
}
int main(){
    Memory disk;
    Guard log(disk);
    Stage txn(disk,log);
    Bytes rec(1024),changed(1024,0x97);
    txn.start();
    txn.read(1024,rec);
    txn.read(2048,rec);
    txn.write(1024,changed);
    txn.read(1024,rec);
    CHECK(disk.reads==1 && rec==changed);
    txn.cancel();
    disk.items[1024]=0x11;
    txn.start();
    txn.read(1024,rec);
    CHECK(disk.reads==2 && rec.front()==0x11);
    txn.write(1120,Bytes{0x12,0x13});
    txn.accept();
    txn.start();
    txn.read(1024,rec);
    CHECK(rec.front()==0x11 && rec[96]==0x12);
    txn.write(1120,Bytes{0x33});
    txn.cancel();
    txn.flush();
    CHECK(log.confirmed==1 && log.prepared==1 && disk.items[1120]==0x12);
    // Do not serve repeated reads to a normal reader after an edit.
    txn.read(1024,rec);disk.items[1024]=0x35;
    txn.read(1024,rec);CHECK(rec.front()==0x35);
    txn.start();
    txn.read(8192,rec);
    txn.fresh(8192,Bytes(pageBytes,0x62));
    txn.read(8192,rec);CHECK(rec.back()==0x62);
    txn.write(1111,Bytes{0x14});
    txn.accept();txn.flush();
    txn.start();
    txn.read(4096,rec);
    txn.accept();
    disk.items[4096]=0x87;
    txn.start();
    txn.read(4096,rec);
    CHECK(rec.front()==0x87);
    // Failure in a reused buffer must not expose partial contents.
    for(U64 pos=0;pos<40*pageBytes;pos+=pageBytes)txn.read(pos,rec);
    disk.interrupt=true;
    REJECT(EIO,txn.read(44*pageBytes,rec));
    disk.interrupt=false;
    // Revisit every recently inspected block before the failed request
    // is retried. A stale tag must not expose 0xAB from the short read.
    for(U64 i=40;i>32;--i){
        txn.read((i-1)*pageBytes,rec);
        CHECK(rec.front()==0x51 && rec.back()==0x51);
    }
    txn.read(44*pageBytes,rec);
    CHECK(rec.front()==0x51);
    txn.read(0,rec);
    CHECK(rec.front()==0x51);
    Bytes end(512);
    txn.read(48*pageBytes,end);CHECK(end.back()==0x51);
    REJECT(EIO,txn.read(48*pageBytes+1,end));
    txn.read(42*pageBytes,rec);
    disk.poison=true;
    REJECT(EIO,txn.read(42*pageBytes,rec));
    disk.poison=false;
    txn.cancel();
    // The cached prefix never shadows an overlapping saved page.
    txn.start();
    txn.read(30*pageBytes,rec);
    txn.write(31*pageBytes,changed);
    Bytes two(2*pageBytes);
    txn.read(30*pageBytes,two);
    CHECK(two.front()==0x51 && two[pageBytes]==0x97 && two.back()==0x51);
    txn.cancel();
    std::cout<<"PASS shared edit reads, exact before images, staged values, cancel, reuse, unaligned end and short-read rejection\n";
}
