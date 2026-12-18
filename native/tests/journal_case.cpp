#include "ledger.hpp"
#include "writer.hpp"
#include "interruption.hpp"
#include <filesystem>
#include <fstream>
using namespace db;
namespace path=std::filesystem;

void attempt(Image& base,int countdown,bool split,bool damage) {
    Home home;
    Interrupt target(base);
    U64 key=0;
    bool success=false;
    Bytes before(29000,7),after(29000,9);
    {
        Ledger journal(home.folder,target);
        CHECK(!journal.recover().adoptDirty);
        REJECT(EBUSY,Ledger::review(home.folder,target));
        REJECT(EBUSY,Ledger other(home.folder,target));
        Writer writer(target,journal);
        writer.start();
        key=writer.create(writer.root(),u"big.bin",false);
        writer.write(key,0,before);
        writer.sync();
        target.until=countdown;
        target.split=split;
        try {
            writer.write(key,0,after);
            writer.sync();
            success=true;
        }catch(const Fault& e){CHECK(e.number==EIO);}
    }
    target.until=-1;
    if(damage) {
        for(auto& f:path::recursive_directory_iterator(home.folder)){
            if(f.path().filename()=="pending") {
                std::fstream file(f.path(),std::ios::in|std::ios::out|std::ios::binary);
                char c;
                file.read(&c,1);
                c^=0x20;file.seekp(0);file.write(&c,1);
                file.close();
                auto same=target.diff;
                REJECT(EIO,Ledger::review(home.folder,target));
                Ledger log(home.folder,target);
                REJECT(EIO,log.recover());
                CHECK(target.diff==same);
                return;
            }
        }
        CHECK(false);
    }
    {
        auto beforeCheck=target.diff;
        CHECK(Ledger::review(home.folder,target));
        CHECK(Ledger::review(home.folder,target));
        CHECK(beforeCheck==target.diff);
        Ledger log(home.folder,target);
        auto receipt=log.recover();
        CHECK(receipt.adoptDirty);
        CHECK(receipt.rolledBack==!success);
        Writer writer(target,log);writer.start();
        auto bytes=writer.fs().get(writer.fs().open(key).need(dataType));
        CHECK(bytes==(success?after:before));
        writer.finish();
        CHECK(!log.hasHistory());
    }
    REJECT(ENOENT,Ledger::review(home.folder,target));
    Inspector checked(target);audit(checked);
    CHECK(checked.get(checked.open(key).need(dataType))==(success?after:before));
}

void rotate(Image& image) {
    Home home;
    Interrupt disk(image);
    U64 file=0;
    Bytes payload(12*65536,71);
    {
        Ledger log(home.folder,disk);
        log.recover();
        Writer v(disk,log);v.start();
        file=v.create(v.root(),u"retained.bin",false);
        v.write(file,0,payload);
        v.sync();
        auto m=v.fs().open(file).need(dataType);
        v.write(file,6*65536+200,Bytes(12000,48));
        copyIn(payload,6*65536+200,Bytes(12000,48));
        v.sync();
        // Middle overwrite splits a receipt. Damage to either half must
        // block replacing the active recovery state.
        for(U64 offset:{0,10*65536}) {
            auto marker=translate(v.fs().g,m,offset).physical;
            CHECK(disk.get(marker,1)==Bytes{71});
            disk.write(marker,Bytes{33});
            REJECT(EIO,log.checkpoint());
            disk.write(marker,Bytes{71});
        }
        log.checkpoint();
        CHECK(log.hasHistory());
        unsigned batches=0;
        for(auto& path:path::recursive_directory_iterator(home.folder))
            if(path.path().parent_path().filename()=="session")++batches;
        CHECK(batches==1);
        v.write(file,133,Bytes{11});
        payload[133]=11;
        v.sync();
        disk.until=0;
        v.resize(file,66000);
        REJECT(EIO,v.sync());
    }
    disk.until=-1;
    {
        Ledger log(home.folder,disk);
        auto status=log.recover();
        CHECK(status.adoptDirty && status.rolledBack);
        Writer v(disk,log);v.start();
        CHECK(v.fs().get(v.fs().open(file).need(dataType))==payload);
        v.finish();
        CHECK(!log.hasHistory());
    }
    Inspector fresh(disk);audit(fresh);
}

int main(int argc,char** argv){
    CHECK(argc==2);
    try {
        Image image(argv[1]);
        for(int failAt=0;failAt<14;++failAt)
            for(auto torn:{false,true})attempt(image,failAt,torn,false);
        attempt(image,0,false,true);
        rotate(image);
        Home home;
        Interrupt disk(image);
        {
            Ledger log(home.folder,disk);
            log.recover();
            Writer writer(disk,log);
            writer.start();
            auto id=writer.create(writer.root(),u"stable",false);
            writer.write(id,0,Bytes(65536,0xcc));
            writer.sync();
            auto m=writer.fs().open(id).need(dataType);
            disk.write(translate(writer.fs().g,m,0).physical+513,Bytes{0xf4});
            REJECT(EIO,writer.finish());
            CHECK(log.hasHistory());
        }
        auto snapshot=disk.diff;
        REJECT(EIO,Ledger::review(home.folder,disk));
        Ledger check(home.folder,disk);
        REJECT(EIO,check.recover());
        CHECK(snapshot==disk.diff);
        std::cout<<"28 interruption points, torn writes, wrong MAC, checkpoint, damaged committed payload, clean restart OK\n";
    }catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<"\n";return 1;}
}
