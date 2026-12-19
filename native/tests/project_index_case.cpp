// SPDX-License-Identifier: MIT
// Count physical pages and active generation changes, never disk throughput.
// The fixture is always read-only. All mutations are in a memory overlay.
#include "writer.hpp"
#include "publish_overlay.hpp"
#include "interruption.hpp"
#include "ledger.hpp"
#include <array>
using namespace db;
namespace {
constexpr unsigned count=160;
struct Disk final:RAMChanges {
    using RAMChanges::RAMChanges;
    U64 reads=0,writes=0,meta=0,stream=0,syncs=0;
    void read(U64 pos,Out out)override{++reads;RAMChanges::read(pos,out);}
    void write(U64 pos,View bytes)override{
        ++writes;
        meta+=bytes.size();
        RAMChanges::write(pos,bytes);
    }
    void writeNew(U64 pos,View bytes)override{
        ++writes;
        stream+=bytes.size();
        RAMChanges::write(pos,bytes);
    }
    void sync()override{++syncs;}
};
struct Audit final:Witness {
    Disk& raw;
    Geometry geometry;
    U64 commits=0,done=0,pages=0,indexes=0,sameIndex=0,sameMft=0;
    U64 duplicateIndex=0,duplicateMft=0;
    explicit Audit(Disk& disk):raw(disk),geometry(Inspector(disk).g){}
    void prepare(const Pages& saved,const Receipts&,const Releases&)override{
        ++commits;
        for(const auto& [at,p]:saved){
            ++pages;
            if(geometry.index==pageBytes && has(p.after,0,"INDX")){
                ++indexes;
                if(has(p.before,0,"INDX") && same(db::protect(restore(p.before,"INDX")),p.after))
                    ++sameIndex;
            }
            if(geometry.record<=pageBytes &&
               (at==geometry.mft*geometry.cluster || at==geometry.mirror*geometry.cluster)){
                const auto old=slice(p.before,0,geometry.record);
                auto updated=db::protect(restore(old,"FILE"));
                if(same(updated,slice(p.after,0,geometry.record)))++sameMft;
            }
        }
    }
    void confirm()override{++done;}
    void report(const char* operation){
        CHECK(commits==done && raw.syncs==2*commits && raw.meta==pageBytes*pages);
        std::cout<<operation<<" transactions="<<done<<" reads="<<raw.reads
                 <<" writes="<<raw.writes<<" protected="<<pages<<" freshBytes="<<raw.stream
                 <<" indexPages="<<indexes<<" unchangedIndex="<<sameIndex
                 <<" unchangedMFT="<<sameMft<<" barriers="<<raw.syncs<<std::endl;
        raw.reads=raw.writes=raw.meta=raw.stream=raw.syncs=0;
        duplicateIndex+=sameIndex;
        duplicateMft+=sameMft;
        commits=done=pages=indexes=sameIndex=sameMft=0;
    }
};
std::u16string name(unsigned i,bool companion=false){
    return decode(std::string(companion?"._":"")+"asset-"+std::to_string(i+1)+".bin");
}
Bytes payload(unsigned i,unsigned version){
    return Bytes(1253+(i*9317)%32768+version*197,std::uint8_t(9+version*77+i));
}
void check(Disk& raw,U64 parent,const std::array<U64,count>& refs,unsigned version,U64 free){
    Inspector fs(raw);
    CHECK(audit(fs,fs.dirty()).free==free);
    auto dir=fs.open(parent);
    auto contents=fs.directory(dir);
    CHECK(contents.size()==count*2);
    for(unsigned i=0;i<count;++i){
        const auto entry=fs.lookup(dir,name(i));
        auto companion=fs.lookup(dir,name(i,true));
        CHECK(entry.ref==refs[i]);
        Bytes expected=payload(i,version && i%3==2?1:0);
        CHECK(read64(entry.key,48)==expected.size());
        CHECK(fs.get(fs.open(entry.ref).need(dataType))==expected);
        CHECK(fs.get(fs.open(companion.ref).need(dataType))==Bytes(4096,std::uint8_t(i+1)));
    }
}

// A stable directory entry and a fully saved draft exist before each rename.
// Stop after a partial first sector at successive physical writes. The next
// session must see *both* prior names, including any untouched index pages.
void interruptedReplace(Disk& disk,U64 parent,U64 prior){
    Home home;
    Interrupt raw(disk);
    constexpr auto tmp=u"recover.tmp";
    const auto target=name(1);
    const auto old=payload(1,0),replacement=payload(1,1);
    U64 staged=0,previousFree=0;
    {
        Ledger journal(home.folder,raw);
        CHECK(!journal.recover().adoptDirty);
        Writer writer(raw,journal);
        writer.start();
        staged=writer.create(parent,tmp,false);
        writer.write(staged,0,replacement);
        writer.sync();
        previousFree=writer.freeCount();
    }
    for(int stop=0;stop<128;++stop){
        raw.until=-1;
        Ledger journal(home.folder,raw);
        const auto recovered=journal.recover();
        CHECK(recovered.adoptDirty && recovered.rolledBack==(stop!=0));
        Writer writer(raw,journal);
        writer.start();
        const auto& fs=writer.fs();
        auto folder=fs.open(parent);
        CHECK(writer.freeCount()==previousFree && fs.directory(folder).size()==2*count+1);
        CHECK(fs.lookup(folder,target).ref==prior && fs.lookup(folder,tmp).ref==staged);
        CHECK(fs.get(fs.open(prior).need(dataType))==old);
        CHECK(fs.get(fs.open(staged).need(dataType))==replacement);
        writer.move(parent,tmp,staged,parent,target,prior);
        raw.split=true;
        raw.until=stop;
        try {writer.sync();}
        catch(const Fault& e){
            CHECK(e.number==EIO && raw.until==0 && writer.failed());
            continue;
        }
        raw.until=-1;
        writer.finish();
        Inspector final(raw);
        CHECK(stop>0 && !final.flags && !journal.hasHistory());
        CHECK(audit(final).free==writer.freeCount());
        auto after=final.open(parent);
        CHECK(final.directory(after).size()==2*count && final.lookup(after,target).ref==staged);
        CHECK(final.get(final.open(staged).need(dataType))==replacement);
        REJECT(ENOENT,final.lookup(after,tmp));
        std::cout<<"PASS recovered both prior names after "<<stop<<" interrupted replacements"<<std::endl;
        return;
    }
    fail(EIO,"unexpectedly large rename transaction");
}

// For an unchanged index, the physical page set must be empty. An edit to
// a sector trailer is stored in the update sequence array, not at its logical
// byte offset. Verify this change survives a round trip and a cancellation.
void sectorTail(Disk& disk,U64 ref){
    Observer witness;
    Stage tx(disk,witness);
    Inspector fs(tx);
    Pool pool(tx,fs,audit(fs));
    const auto original=fs.open(ref);
    const auto items=fs.directory(original);
    CHECK(original.need(indexStore,directoryTree).external);
    CHECK(!original.need(bitmap,directoryTree).external);
    auto stage=[&](const auto& source){
        auto folder=original;
        tx.start();pool.begin();
        writeTree(fs,tx,pool,folder,source);
        return fs.directory(folder);
    };
    CHECK(stage(items).size()==items.size() && tx.pageCount()==0);
    pool.cancel();tx.cancel();
    for(size_t idx=0;idx<items.size();++idx){
        auto& entry=items[idx];
        if(entry.page==hole)continue;
        for(size_t b=8;b<40;++b){
            if((entry.offset+16+b)%512!=510)continue;
            auto changed=items;
            changed[idx].key[b]^=1;
            auto actual=stage(changed);
            CHECK(tx.pageCount()==1 && actual.size()==items.size());
            CHECK(actual[idx].key==changed[idx].key && actual[idx].ref==entry.ref);
            pool.cancel();tx.cancel();
            CHECK(!tx.changed() && fs.directory(original)[idx].key==entry.key);
            std::cout<<"PASS restored sector-tail byte and cancellation"<<std::endl;
            return;
        }
    }
    fail(EIO,"fixture lacks a sector tail in the timestamp fields");
}

}
int main(int argc,char** argv)try{
    CHECK(argc==2 || argc==3);
    Image image(argv[1]);
    Disk disk(image);
    Audit log(disk);
    Writer w(disk,log);
    w.start();
    auto dir=w.create(w.root(),u"工程索引",true);
    w.sync();
    std::array<U64,count> refs{};
    log.report("start");
    for(unsigned i=0;i<count;++i){
        auto ref=refs[i]=w.create(dir,name(i),false);
        w.sync();
        auto peer=w.create(dir,name(i,true),false);
        w.sync();
        w.write(peer,0,Bytes(4096,std::uint8_t(i+1)));
        w.sync();
        w.write(ref,0,payload(i,0));
        w.sync();
    }
    CHECK(log.commits==4*count);
    log.report("create");
    check(disk,dir,refs,0,w.freeCount());
    disk.reads=0;
    for(unsigned round=0;round<2;++round){
        for(unsigned i=0;i<count;++i){
            auto bytes=payload(i,0);
            if(!round)for(auto& b:bytes)b^=0x9E;
            w.write(refs[i],0,bytes);
            w.sync();
        }
        CHECK(log.commits==count);
        log.report(round?"restore":"overwrite");
        Inspector after(disk);
        CHECK(audit(after,true).free==w.freeCount());
        for(unsigned i=0;i<count;++i){
            auto bytes=payload(i,0);
            if(!round)for(auto& b:bytes)b^=0x9E;
            CHECK(after.get(after.open(refs[i]).need(dataType))==bytes);
        }
        disk.reads=0;
    }
    for(unsigned i=2;i<count;i+=3){
        constexpr auto tmp=u"draft.tmp";
        auto draft=w.create(dir,tmp,false);
        w.sync();
        w.write(draft,0,payload(i,1));
        w.sync();
        w.move(dir,tmp,draft,dir,name(i),refs[i]);
        w.sync();
        refs[i]=draft;
    }
    CHECK(log.commits==3*(count/3));
    log.report("replace");
    w.finish();
    check(disk,dir,refs,1,w.freeCount());
    CHECK(!Inspector(disk).flags);
    // A pure update-sequence increment is not a directory change.
    CHECK(!log.duplicateIndex);
    CHECK(!log.duplicateMft);
    if(log.geometry.index==pageBytes)sectorTail(disk,dir);
    interruptedReplace(disk,dir,refs[1]);
    if(argc==3)publishOverlay(disk,argv[2]);
    std::cout<<"PASS all companions, exact byte content, replacement IDs, allocation and MFT"<<std::endl;
    return 0;
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<'\n';return 1;}
