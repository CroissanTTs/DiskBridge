// SPDX-License-Identifier: MIT
#include "ledger.hpp"
#include "writer.hpp"
#include "interruption.hpp"
#include <random>
using namespace db;

namespace {
constexpr U64 chunk=256*1024;
Bytes content(const Inspector& fs,U64 ref) {
    return fs.get(fs.open(ref).need(dataType),16*chunk);
}
struct Count:Interrupt {
    using Interrupt::Interrupt;
    U64 streamed=0,applied=0;
    void writeNew(U64 at,View bytes) override {
        streamed+=bytes.size();
        Interrupt::write(at,bytes);
    }
    void write(U64 at,View bytes) override {
        applied+=bytes.size();
        Interrupt::write(at,bytes);
    }
};
void ranges(Image& base) {
    Home home;
    Count disk(base);
    Ledger log(home.folder,disk);
    log.recover();
    Writer w(disk,log);w.start();
    U64 id=w.create(w.root(),u"覆写 A.mov",false);
    Bytes expected(chunk*8,33);
    w.write(id,0,expected);
    w.setXattr(id,"com.example.original",Bytes{73},0);
    w.sync();
    const auto free=w.freeCount();
    const auto sd=securityDescriptor(w.fs(),w.fs().open(id));
    for(unsigned pass=0;pass<3;++pass){
        disk.streamed=disk.applied=0;
        auto old=expected;
        for(U64 at=0;at<expected.size();at+=chunk) {
            Bytes data(chunk,std::uint8_t(110+pass+at/chunk));
            w.write(id,at,data);
            copyIn(expected,at,data);
        }
        CHECK(content(w.fs(),id)==expected);
        // Before commit the old file, its name and its allocation are intact.
        Inspector before(disk);
        CHECK(content(before,id)==old && audit(before,true).free==free);
        CHECK(disk.streamed==expected.size() && !disk.applied);
        CHECK(w.freeCount()==free);
        w.sync();
        CHECK(disk.applied<128*1024);
        Inspector after(disk);
        CHECK(content(after,id)==expected && audit(after,true).free==free);
        CHECK(after.lookup(after.slot(5),u"覆写 A.mov").ref==id);
        CHECK(xattrs(after,after.open(id)).at("com.example.original")==Bytes{73});
        CHECK(securityDescriptor(after,after.open(id))==sd);
        CHECK(after.open(id).need(dataType).runs.size()<6);
    }
    auto patch=[&](U64 at,U64 n,std::uint8_t value){
        Bytes data(n,value);
        w.write(id,at,data);copyIn(expected,at,data);
        CHECK(content(w.fs(),id)==expected);
    };
    // Partial, unaligned and repeated overlapping updates before one flush.
    disk.streamed=0;
    patch(11,185,2);
    CHECK(!disk.streamed);
    patch(128,chunk*2,3);
    CHECK(disk.streamed>=chunk);
    patch(chunk,chunk*2,4);
    patch(chunk,chunk*2,5);
    patch(chunk+17,514,6);
    w.sync();
    CHECK(w.freeCount()==free);
    log.checkpoint();
    patch(2*chunk,4*chunk,91);
    w.resize(id,chunk*3+1);expected.resize(chunk*3+1);
    w.sync();
    w.resize(id,8*chunk);expected.resize(8*chunk);
    patch(7*chunk,chunk,65);
    w.finish();
    Inspector checked(disk);
    CHECK(content(checked,id)==expected && audit(checked).free==free);
}
void mixed(Image& base) {
    // Compare every sync with the full-byte oracle, including unaligned
    // edges, revisits to the same data and writes across existing runs.
    Home home;
    Count disk(base);
    Ledger log(home.folder,disk);log.recover();
    Writer w(disk,log);w.start();
    U64 id=w.create(w.root(),u"mixed.mov",false);
    std::mt19937_64 rng(20261218);
    Bytes expected(15*chunk+319);
    for(auto& c:expected)c=std::uint8_t(rng());
    w.write(id,0,expected);w.sync();
    U64 free=w.freeCount();
    for(unsigned pass=0;pass<12;++pass) {
        auto before=expected;
        for(unsigned i=0;i<12;++i){
            auto n=1+rng()%(chunk*2);
            U64 at=rng()%(expected.size()-n);
            if(i%3==0){at=(rng()%14)*chunk;n=chunk;}
            if(i==11)at=expected.size()-n;
            Bytes change(n,std::uint8_t(17*pass+i));
            copyIn(expected,at,change);
            w.write(id,at,change);
            auto first=at?at-1:at;
            Bytes range(std::min<U64>(n+2,expected.size()-first));
            CHECK(w.fs().readFile(w.fs().open(id),first,range)==range.size());
            CHECK(same(range,slice(expected,first,range.size())));
        }
        CHECK(content(Inspector(disk),id)==before);
        w.sync();
        Inspector fs(disk);
        CHECK(content(fs,id)==expected && audit(fs,true).free==free);
        if(pass==5)log.checkpoint();
    }
    w.finish();Inspector fs(disk);
    CHECK(content(fs,id)==expected && audit(fs).free==free);
}
void fallback(Image& base,bool fragmented) {
    // Leave either no space or only disjoint one-cluster holes.
    RAMChanges almostFull(base);
    U64 id=0;
    Observer witness;
    Bytes expected(2*chunk,8);
    {
        Writer w(almostFull,witness);w.start();
        id=w.create(w.root(),u"full.data",false);
        w.write(id,0,expected);w.finish();
    }
    Inspector fs(almostFull);
    auto map=fs.slot(6).need(dataType);
    Stage stage(almostFull,witness);
    stage.start();
    auto mask=fs.get(map,64*1024*1024);
    for(auto& b:mask)b|=fragmented?0x55:0xff;
    mappedWrite(stage,fs.g,map,0,mask);
    stage.accept();stage.flush();
    Count disk(almostFull);
    Writer w(disk,witness);w.start();
    auto free=w.freeCount();
    CHECK(fragmented ? free>2*chunk/fs.g.cluster : free==0);
    w.write(id,chunk,Bytes(chunk,12));
    CHECK(disk.streamed==0 && content(fs,id)==expected);
    copyIn(expected,chunk,Bytes(chunk,12));
    w.finish();
    Inspector checked(disk);
    CHECK(content(checked,id)==expected && audit(checked).free==free);
}
void smallSequential(Image& base) {
    Home home;Count disk(base);
    Ledger log(home.folder,disk);log.recover();
    Writer w(disk,log);w.start();
    const U64 block=w.fs().g.cluster;
    auto id=w.create(w.root(),u"small-blocks.bin",false);
    Bytes expected(4*chunk,79);
    w.write(id,0,expected);w.sync();
    auto free=w.freeCount();
    disk.streamed=0;
    if(block<65536) {
        for(U64 pos=0;pos+block<=expected.size();pos+=3*block){
            Bytes data(block,std::uint8_t(pos/block));
            w.write(id,pos,data);copyIn(expected,pos,data);
        }
        CHECK(!disk.streamed);
        w.sync();
    }
    auto before=expected;
    for(U64 at=0;at<expected.size();at+=block) {
        Bytes bytes(block,std::uint8_t(at/block+9));
        w.write(id,at,bytes);copyIn(expected,at,bytes);
    }
    CHECK(disk.streamed>=expected.size()-65536 && w.freeCount()==free);
    CHECK(content(Inspector(disk),id)==before);
    CHECK(content(w.fs(),id)==expected);
    w.finish();
    Inspector checked(disk);
    CHECK(audit(checked).free==free && content(checked,id)==expected);
    CHECK(checked.open(id).need(dataType).runs.size()<=4);
}
void afterMount(Image& base) {
    // A previous session filled the usual allocation start. A mount resets
    // the normal allocation cursor, but space beyond the file is still free.
    Count disk(base);Observer log;
    U64 id=0;
    {
        Writer w(disk,log);w.start();
        if(w.fs().g.cluster!=4096){w.finish();return;}
        id=w.create(w.root(),u"long-allocated-file.mov",false);
        w.resize(id,64*1024*1024);
        w.write(id,0,Bytes(chunk,26));w.finish();
    }
    Inspector before(disk);
    auto free=audit(before).free;
    auto old=before.open(id).need(dataType);
    Bytes expected(chunk,90);
    disk.streamed=0;
    {
        Writer w(disk,log);w.start();
        w.write(id,0,expected);
        CHECK(disk.streamed==chunk);
        w.finish();
    }
    Inspector final(disk);
    CHECK(audit(final).free==free);
    auto updated=final.open(id).need(dataType);
    CHECK(updated.size()==old.size() && updated.valid==old.valid && updated.space()==old.space());
    CHECK(translate(final.g,old,0).physical!=translate(final.g,updated,0).physical);
    Bytes got(chunk);
    final.range(updated,0,got);
    CHECK(got==expected);
}
void damage(Image& base) {
    // Only the displaced extent loses its receipt. The two untouched
    // neighbours and the new data must all remain protected.
    Home home;Count disk(base);
    {
        Ledger log(home.folder,disk);log.recover();
        Writer w(disk,log);w.start();
        auto id=w.create(w.root(),u"evidence.mov",false);
        w.write(id,0,Bytes(3*chunk,43));w.sync();
        const auto& g=w.fs().g;
        auto previous=w.fs().open(id).need(dataType);
        w.write(id,chunk,Bytes(chunk,99));w.sync();
        auto updated=w.fs().open(id).need(dataType);
        auto former=translate(g,previous,chunk).physical;
        CHECK(former!=translate(g,updated,chunk).physical);
        disk.write(former,Bytes{15});
        log.verifyCommitted();
        for(auto pos:{0ull,1ull,2ull}){
            auto at=translate(g,updated,pos*chunk).physical+711;
            auto saved=disk.get(at,1);
            disk.write(at,Bytes{14});
            REJECT(EIO,log.verifyCommitted());
            disk.write(at,saved);
        }
        log.verifyCommitted();
        disk.write(translate(g,updated,chunk).physical+517,Bytes{11});
        REJECT(EIO,w.finish());
        CHECK(log.hasHistory());
    }
    auto damaged=disk.diff;
    REJECT(EIO,Ledger::review(home.folder,disk));
    Ledger log(home.folder,disk);
    REJECT(EIO,log.recover());
    CHECK(disk.diff==damaged);
}
bool interrupt(Image& base,int until,bool torn) {
    Home home;
    Count disk(base);
    U64 id=0,free=0;
    Bytes before(3*chunk,87);
    Bytes replacement(chunk,21),after=before;
    copyIn(after,chunk,replacement);
    bool done=false;
    {
        Ledger log(home.folder,disk);log.recover();
        Writer w(disk,log);w.start();
        id=w.create(w.root(),u"Clip.mp4",false);w.write(id,0,before);
        w.sync();free=w.freeCount();
        disk.until=until;disk.split=torn;
        try {
            w.write(id,chunk,replacement);
            w.sync();done=true;
        } catch(const Fault& e) { CHECK(e.number==EIO); }
    }
    disk.until=-1;
    auto prior=disk.diff;
    CHECK(Ledger::review(home.folder,disk) && prior==disk.diff);
    Ledger log(home.folder,disk);
    auto status=log.recover();
    CHECK(status.adoptDirty);
    // A failed initial data write has no published metadata to roll back.
    CHECK(status.rolledBack==(!done && until>0));
    Writer w(disk,log);w.start();
    CHECK(content(w.fs(),id)==(done?after:before));
    w.finish();
    Inspector checked(disk);
    CHECK(audit(checked).free==free && content(checked,id)==(done?after:before));
    return done;
}
}
int main(int argc,char** argv)try{
    CHECK(argc==2);Image source(argv[1]);
    smallSequential(source);afterMount(source);ranges(source);mixed(source);fallback(source,false);fallback(source,true);damage(source);
    int points=0;
    for(bool split:{false,true}) {
        int i=0;
        while(!interrupt(source,i,split)){++i;CHECK(i<20);}
        CHECK(i>=3);points+=i;
    }
    std::cout<<"Same-file range redirection, 144 mixed writes, damage detection, full/fragmented volume, "<<points
             <<" interrupted or torn operations, allocation and restart verified\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
