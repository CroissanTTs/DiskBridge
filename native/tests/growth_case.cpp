// SPDX-License-Identifier: MIT
// A project edits many nonadjacent chunks before growing the same file.
#include "writer.hpp"
#include "ledger.hpp"
#include "interruption.hpp"
#include <iostream>
using namespace db;
namespace {
constexpr U64 part=65536;
void interruption(Image& original,bool fault) {
    Interrupt disk(original);
    Home home;
    U64 id=0,neighbor=0;
    Bytes content,other;
    size_t boundary=0;
    bool compacted=false;
    {
        Ledger log(home.folder,disk);
        log.recover();
        Writer w(disk,log);
        w.start();
        id=w.create(w.root(),std::u16string(96,u'x')+u"素材.mov",false);
        neighbor=w.create(w.root(),u"邻近的数据.bin",false);
        w.setXattr(id,"user.project",Bytes{33,77,12},0);
        w.sync();
        for(unsigned i=0;i<360 && !compacted;++i){
            Bytes a(part,uint8_t(i)),b(part,uint8_t(i^0x47));
            put64(a,0,i);
            put64(b,16,i+1);
            w.write(neighbor,other.size(),b);
            other.insert(other.end(),b.begin(),b.end());
            auto previous=w.fs().open(id).need(dataType).runs.size();
            w.write(id,content.size(),a);
            content.insert(content.end(),a.begin(),a.end());
            auto now=w.fs().open(id).need(dataType).runs.size();
            compacted=now<previous;
            if(compacted){
                // An interrupted commit must expose the prior group, including
                // the companion file. Test a torn sector as well as adoption.
                CHECK(w.fs().get(w.fs().open(id).need(dataType),content.size())==content);
                if(fault){
                    disk.until=1;
                    disk.split=true;
                    REJECT(EIO,w.sync());
                    disk.until=-1;
                    content.resize(boundary);
                    other.resize(boundary);
                }else w.sync();
            }else if((i&7)==7) {
                w.sync();
                boundary=content.size();
            }
        }
        CHECK(compacted);
    }
    Ledger reopen(home.folder,disk);
    auto proof=reopen.recover();
    CHECK(proof.adoptDirty && bool(proof.rolledBack)==fault);
    Writer close(disk,reopen);
    close.start();close.finish();
    Inspector verify(disk);
    (void)audit(verify);
    CHECK(verify.get(verify.open(id).need(dataType),content.size())==content);
    CHECK(verify.get(verify.open(neighbor).need(dataType),other.size())==other);
    CHECK(xattrs(verify,verify.open(id)).at("user.project")==Bytes({33,77,12}));
    std::cout<<"PASS coalescing in a group, preserved companion and properties after "
             <<(fault?"torn sector":"committed restart")<<"\n";
}
void extend(Image& original,unsigned n) {
    RAMChanges disk(original);
    Observer observer;
    Writer w(disk,observer);
    w.start();
    auto name=std::u16string(n,u'x')+u".sparseimage";
    const U64 id=w.create(w.root(),name,false);
    Bytes content(16*1024*1024,0x4f);
    w.write(id,0,content);
    w.sync();
    Bytes different(part,0x2d);
    for (unsigned i=0;i<96;++i) {
        const U64 at=(2*((i*41)%96)+1)*part;
        w.write(id,at,different);
        copyIn(content,at,different);
        if(i%8==7)w.sync();
    }
    w.sync();
    auto rec=w.fs().open(id);
    auto used=read32(rec.wire(w.fs().g),24);
    auto runs=rec.need(dataType).runs.size();
    const auto free=w.freeCount();
    // Force a discontiguous append even if the last band was relocated.
    try{
        for(unsigned i=0;i<280;++i){
            auto neighbor=w.create(w.root(),u"part"+std::u16string(1,char16_t(0x4e00+i))+u".dat",false);
            different[0]=uint8_t(i);
            different[31]=uint8_t(i>>8);
            w.write(neighbor,0,different);
            w.sync();
            if(i%3)w.resize(id,content.size()+part);
            w.write(id,content.size(),different);
            w.sync();
            content.insert(content.end(),different.begin(),different.end());
        }
    } catch(const Fault& f){
        std::cerr<<"FAILED append, name "<<n<<" used "<<used<<" runs "<<runs<<" free clusters "
                 <<free<<" "<<f.what()<<" errno="<<f.number<<"\n";
        throw;
    }
    CHECK(runs<=4 || w.fs().g.record-used>=256);
    w.finish();
    Inspector verify(disk);
    CHECK(verify.get(verify.open(id).need(dataType),content.size())==content);
    (void)audit(verify);
    std::cout<<"PASS 280 interleaved appends after 96 mixed edits, name "<<n<<" used "<<used<<" runs "<<runs<<"\n";
}
}
int main(int argc,char**argv)try{
    CHECK(argc==2);
    Image original(argv[1]);
    interruption(original,false);
    interruption(original,true);
    for(auto n:{3u,11u,27u,36u,58u,77u,91u,117u,164u})extend(original,n);
    return 0;
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 2;}
