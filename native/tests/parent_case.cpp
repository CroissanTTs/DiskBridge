// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "test_device.hpp"
using namespace db;
struct Trace:RAMChanges {
    using RAMChanges::RAMChanges;
    U64 watched=hole, size=0, count=0;
    void read(U64 start,Out out)override{
        if(start<=watched && within(out.size(),watched-start,size))++count;
        RAMChanges::read(start,out);
    }
};
int main(int argc,char** argv)try {
    CHECK(argc==2);
    Image file(argv[1]);
    Trace disk(file);
    Observer log;
    Writer writer(disk,log);
    writer.start();
    auto dir=writer.create(writer.root(),u"small-files",true);
    for(int n=0;n<42;++n)writer.create(dir,decode("older-file-"+std::to_string(n)),false);
    auto target=writer.create(dir,u"zz-latest",false);
    auto& volume=writer.fs();
    CHECK(volume.open(dir).find(indexStore,directoryTree));
    disk.size=volume.g.record;
    disk.watched=translate(volume.g,volume.mft.need(dataType),refIndex(dir)*disk.size).physical;
    writer.sync();
    disk.count=0;
    Bytes part(volume.g.cluster,0x61);
    for(int n=0;n<256;++n)writer.write(target,n*part.size(),part);
    std::cout<<"Parent MFT record reads in 256 sequential writes: "<<disk.count<<std::endl;
    CHECK(disk.count>=1 && disk.count<=2);
    writer.sync();
    writer.setTimes(dir,UINT64_MAX,132987000123456789ull,UINT64_MAX,UINT64_MAX);
    writer.write(target,0,Bytes{77});
    writer.create(dir,u"01-reorders-index",false);
    writer.write(target,1,Bytes{88});
    writer.move(dir,u"zz-latest",target,writer.root(),u"after-move",0);
    writer.write(target,2,Bytes{99});
    writer.finish();
    Inspector checked(disk);
    CHECK(!checked.flags && audit(checked).free==writer.freeCount());
    Bytes data(256*part.size());
    CHECK(checked.readFile(checked.open(target),0,data)==data.size());
    CHECK(data.size()==256*part.size() && data.at(0)==77 && data.at(1)==88 && data.at(2)==99 && data.back()==0x61);
    auto parent=checked.directory(checked.open(writer.root()));
    auto entry=std::find_if(parent.begin(),parent.end(),[&](const Entry& e){return e.ref==target;});
    CHECK(entry!=parent.end() && entry->name()==u"after-move" && read64(entry->key,48)==data.size());
    CHECK(checked.directory(checked.open(dir)).size()==43);
    std::cout<<"Parent refresh after flush, metadata, reindex and cross-directory rename OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<std::endl;return 1;}
