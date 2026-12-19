// SPDX-License-Identifier: MIT
// All combinations of whole, absent and torn metadata pages in the last
// payload-bearing transaction. A frozen read-only image backs the RAM map.
#include "channel.hpp"
#include "ledger.hpp"
#include "writer.hpp"
#include "interruption.hpp"
#include <condition_variable>
#include <mutex>
#include <set>
using namespace db;
namespace {
struct Simulate:RAMChanges {
    using RAMChanges::RAMChanges;
    std::mutex guard;
    std::condition_variable ready;
    bool active=false, fault=false, racing=false;
    unsigned barriers=0, inside=0;
    std::set<U64> touched;
    std::map<U64,unsigned> pattern;
    void read(U64 at,Out out) override{
        std::lock_guard held(guard);
        RAMChanges::read(at,out);
    }
    void write(U64 at,View data) override{
        std::unique_lock held(guard);
        if(!active || !barriers){ RAMChanges::write(at,data);return; }
        CHECK(barriers==1 && data.size()==pageBytes && touched.insert(at).second);
        if(++inside>1)racing=true;
        ready.notify_all();
        if(!racing)ready.wait_for(held,std::chrono::milliseconds(100),[&]{return racing;});
        if(!fault || pattern.at(at)==2)RAMChanges::write(at,data);
        else if(pattern.at(at)==1){
            // Even sectors reached the SSD. Odd sectors have old data.
            for(unsigned i=0;i<pageBytes;i+=1024)RAMChanges::write(at+i,slice(data,i,512));
        }
        --inside;
    }
    void sync() override{
        std::lock_guard held(guard);
        if(!active)return;
        CHECK(!inside);
        if(++barriers==2 && fault)fail(EIO,"second barrier interrupted");
    }
};
std::set<U64> attempt(Image& base,const std::map<U64,unsigned>& pattern){
    Home dir;
    Simulate disk(base);
    disk.fault=!pattern.empty();disk.pattern=pattern;
    Bytes old(1<<20,0x37),now(1<<20,0xAE);
    U64 ref;
    {
        Channel link(disk,6,true);
        Ledger journal(dir.folder,link);
        CHECK(!journal.recover().adoptDirty);
        Writer writer(link,journal);
        writer.start();
        ref=writer.create(writer.root(),u"project.bin",false);
        writer.write(ref,0,old);
        writer.sync();
        disk.active=true;
        writer.write(ref,0,now);
        if(disk.fault){REJECT(EIO,writer.sync());CHECK(link.failed());}
        else writer.sync();
        CHECK(disk.racing && disk.barriers==2 && !disk.inside);
        disk.active=false;
    }
    CHECK(!pattern.size() || pattern.size()==disk.touched.size());
    auto checkpoint=disk.diff;
    CHECK(Ledger::review(dir.folder,disk));
    CHECK(disk.diff==checkpoint);
    Ledger journal(dir.folder,disk);
    auto state=journal.recover();
    CHECK(state.adoptDirty && state.rolledBack==disk.fault);
    Writer writer(disk,journal);
    writer.start();
    CHECK(writer.fs().get(writer.fs().open(ref).need(dataType))==(disk.fault?old:now));
    writer.finish();
    CHECK(!journal.hasHistory());
    Inspector final(disk);
    CHECK(!final.flags && audit(final).free==writer.freeCount());
    CHECK(final.get(final.open(ref).need(dataType))==(disk.fault?old:now));
    return disk.touched;
}
}
int main(int argc,char** argv)try{
    CHECK(argc==2);
    Image base(argv[1]);
    const auto keys=attempt(base,{});
    CHECK(keys.size()>=2 && keys.size()<=7);
    unsigned total=1;
    for(size_t i=0;i<keys.size();++i)total*=3;
    std::cout<<keys.size()<<" disjoint pages, "<<total<<" power-loss patterns"<<std::endl;
    for(unsigned i=0;i<total;++i){
        std::map<U64,unsigned> layout;
        unsigned current=i;
        for(auto at:keys){layout[at]=current%3;current/=3;}
        CHECK(attempt(base,layout)==keys);
    }
    std::cout<<"PASS verified prior generation, NTFS allocation and clean close after every interrupted publish\n";
}catch(const Fault& error){
    std::cerr<<error.number<<" "<<error.what()<<"\n";
    return 1;
}
