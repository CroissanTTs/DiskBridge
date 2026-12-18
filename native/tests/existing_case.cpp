// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "interruption.hpp"
#include "ledger.hpp"
using namespace db;
static bool attempt(Image& base,U64 parent,U64 child,U64 table,const Bytes& before,
                    const std::vector<Entry>& original,int point,bool torn) {
    Home local;
    Interrupt target(base);
    bool success=false;
    {
        Ledger journal(local.folder,target);
        CHECK(!journal.recover().adoptDirty);
        Writer v(target,journal);v.start();
        v.remove(parent,u"1.txt",child);
        target.until=point;
        target.split=torn;
        try { v.sync(); success=true; }
        catch(const Fault& e){ CHECK(e.number==EIO); }
    }
    target.until=-1;
    {
        Ledger journal(local.folder,target);
        auto receipt=journal.recover();
        CHECK(receipt.adoptDirty && receipt.rolledBack==!success);
        Writer v(target,journal);v.start();v.finish();
        CHECK(!journal.hasHistory());
    }
    Inspector checkDisk(target);
    audit(checkDisk);
    auto folder=checkDisk.open(parent);
    if(success){
        REJECT(ESTALE,checkDisk.open(child));
        REJECT(ENOENT,checkDisk.lookup(folder,u"1.txt"));
    }else{
        CHECK(checkDisk.lookup(folder,u"1.txt").ref==child);
        CHECK(checkDisk.get(checkDisk.open(child).need(dataType))==before);
    }
    auto actual=checkDisk.objectIndex(checkDisk.open(table));
    auto expected=original;
    if(success)std::erase_if(expected,[child](const auto& item){return item.ref==child;});
    CHECK(expected.size()==actual.size());
    for(size_t i=0;i<actual.size();++i)
        CHECK(actual[i].ref==expected[i].ref && actual[i].key==expected[i].key);
    return success;
}

int main(int argc,char** argv) {
    CHECK(argc==2);
    try {
        Image image(argv[1]);RAMChanges disk(image);Observer log;
        Writer v(disk,log);v.start();
        auto root=v.fs().open(v.root());
        auto folder=v.fs().lookup(root,u"test").ref;
        auto parent=v.fs().open(folder);
        CHECK(refIndex(folder)<64 && !parent.find(security));
        auto child=v.fs().lookup(parent,u"1.txt").ref;
        CHECK(refIndex(child)<64);
        auto bytes=v.fs().get(v.fs().open(child).need(dataType));
        auto objectRef=v.fs().lookup(v.fs().slot(11),u"$ObjId").ref;
        auto entries=v.fs().objectIndex(v.fs().open(objectRef));
        CHECK(std::count_if(entries.begin(),entries.end(),[&](auto& item){return item.ref==child;})==1);
        for(bool split:{false,true}){
            int point=0;
            while(!attempt(image,folder,child,objectRef,bytes,entries,point,split)){
                ++point;
                CHECK(point<64);
            }
            CHECK(point>0);
            std::cout<<point<<(split?" interrupted pages after one sector":" interrupted page writes")
                     <<" recovered with consistent directory, data and object ids\\n";
        }
        {
            RAMChanges altered(image);
            Inspector current(altered);
            auto victim=current.open(child);
            auto& guid=victim.need(objectId);
            auto bad=guid.value;
            bad[0]^=4;
            guid.setValue(std::move(bad));
            auto at=translate(current.g,current.mft.need(dataType),refIndex(child)*current.g.record);
            altered.write(at.physical,victim.wire(current.g));
            Observer witness;
            Writer rejecting(altered,witness);rejecting.start();
            auto snapshot=altered.diff;
            REJECT(EIO,rejecting.remove(folder,u"1.txt",child));
            rejecting.sync();
            CHECK(snapshot==altered.diff);
            rejecting.finish();
        }
        auto created=v.create(folder,u"from-mac",true);
        auto file=v.create(created,u"phone.jpg",false);
        v.write(file,0,Bytes(23579,0x31));
        v.sync();
        CHECK(!v.fs().get(v.fs().open(file).need(security)).empty());
        v.move(folder,u"1.txt",child,created,u"renamed.txt",0);
        CHECK(v.fs().get(v.fs().open(child).need(dataType))==bytes);
        v.move(created,u"renamed.txt",child,folder,u"1.txt",0);
        v.sync();
        v.remove(folder,u"1.txt",child);
        v.finish();
        Inspector after(disk);audit(after);
        REJECT(ESTALE,after.open(child));
        auto current=after.objectIndex(after.open(objectRef));
        CHECK(current.size()+1==entries.size());
        for(auto& saved:current)CHECK(saved.ref!=child && std::any_of(entries.begin(),entries.end(),
            [&](auto& e){return e.key==saved.key;}));
        CHECK(after.get(after.open(file).need(dataType))==Bytes(23579,0x31));
        // An inconsistent security copy must make creation fail atomically.
        disk.reset();
        auto secure=Inspector(disk).slot(9).need(dataType,u"$SDS");
        auto raw=v.fs().get(secure,1024*1024);
        U64 key=read32(parent.need(si).value,52);
        U64 pos=0;
        while(pos+20<raw.size() && read32(raw,pos+4)!=key){
            CHECK(read32(raw,pos+16)>0);
            pos=up(pos+read32(raw,pos+16),16);
        }
        CHECK(pos+20<raw.size());
        for(U64 at:{pos+24,pos+262144+24}){
            disk.reset();
            auto address=translate(after.g,secure,at).physical;
            disk.write(address,Bytes{uint8_t(raw[at]^1)});
            Observer j;Writer other(disk,j);
            other.start();
            REJECT(EIO,other.create(folder,u"must-not-exist",false));
            REJECT(ENOENT,other.fs().lookup(parent,u"must-not-exist"));
            other.finish();
        }
        std::cout<<"Existing Windows folder, inherited security, sub-64 records, mismatched descriptors rejected OK\n";
    }catch(const Fault& e){std::cerr<<"existing-record test "<<e.what()<<" "<<e.number<<std::endl;return 1;}
}
