#include "ledger.hpp"
#include "writer.hpp"
#include "interruption.hpp"
#include <filesystem>
#include <fstream>
#include <thread>
#include <chrono>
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

// A replacement with identical bytes is still a different journal file.
// Never confirm it, even when the directory and the key are unchanged.
void replacedIntent(Image& image,int barrier) {
    Home home;
    struct Changed:RAMChanges {
        using RAMChanges::RAMChanges;
        int step=0,target=0;
        path::path folder;
        void sync()override{
            if(!target || ++step!=target)return;
            auto pending=folder/"pending";
            auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(!path::exists(pending) && std::chrono::steady_clock::now()<limit)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            CHECK(path::exists(pending));
            path::copy_file(pending,folder/"replacement");
            path::rename(pending,folder/"original");
            path::rename(folder/"replacement",pending);
        }
    } disk(image);
    U64 ref=0;
    const Bytes stable(65536,0x45);
    {
        Ledger log(home.folder,disk);log.recover();
        Writer w(disk,log);w.start();
        ref=w.create(w.root(),u"untouched",false);
        w.write(ref,0,stable);w.sync();
        for(auto& f:path::directory_iterator(home.folder))
            if(f.is_directory())disk.folder=f.path()/"session";
        CHECK(!disk.folder.empty());
        w.write(ref,0,Bytes(stable.size(),0xc5));
        auto before=disk.diff;
        disk.target=barrier;
        REJECT(EIO,w.sync());
        CHECK(w.failed() && disk.step==barrier);
        CHECK((before==disk.diff)==(barrier==1));
        CHECK(path::exists(disk.folder/"pending") && path::exists(disk.folder/"original"));
        path::rename(disk.folder/"original",disk.folder/"pending");
        disk.target=0;
    }
    CHECK(Ledger::review(home.folder,disk));
    Ledger log(home.folder,disk);CHECK(log.recover().rolledBack);
    Writer reopened(disk,log);reopened.start();
    CHECK(reopened.fs().get(reopened.fs().open(ref).need(dataType),stable.size())==stable);
    reopened.finish();
    std::cout<<"PASS changed rollback file at barrier "<<barrier<<" refused and earlier state recovered\n";
}

// Pause the *first* device barrier until the independent durable intent
// exists. A crash here may discard every fresh extent. No visible byte can
// depend on the new data, and recovery must still restore the prior version.
void earlyIntent(Image& image) {
    Home home;
    struct Stalled:RAMChanges {
        using RAMChanges::RAMChanges;
        bool armed=false,sawPending=false;
        std::string root;
        void sync()override{
            if(!armed)return;
            armed=false;
            auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(2);
            do{
                sawPending=path::exists(path::path(root)/"pending");
                if(sawPending)break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }while(std::chrono::steady_clock::now()<limit);
            fail(EIO,"stalled first barrier");
        }
    } disk(image);
    Bytes original(1024*1024+37,17);
    U64 file=0;
    {
        Ledger log(home.folder,disk);log.recover();
        Writer writer(disk,log);writer.start();
        file=writer.create(writer.root(),u"prepare.bin",false);
        writer.write(file,0,original);writer.sync();
        for(const auto& f:path::directory_iterator(home.folder))
            if(f.is_directory())disk.root=(f.path()/"session").string();
        CHECK(!disk.root.empty() && path::is_directory(disk.root));
        auto prior=disk.diff;
        writer.write(file,0,Bytes(original.size(),55));
        disk.armed=true;
        REJECT(EIO,writer.sync());
        check(disk.sawPending,EINVAL,"intent waited for device barrier");
        // Simulate a controller losing all unflushed new pages.
        disk.diff=std::move(prior);
    }
    CHECK(Ledger::review(home.folder,disk));
    Ledger log(home.folder,disk);
    auto status=log.recover();
    CHECK(status.adoptDirty && status.rolledBack);
    Writer writer(disk,log);writer.start();
    CHECK(writer.fs().get(writer.fs().open(file).need(dataType),original.size())==original);
    writer.finish();
    CHECK(!log.hasHistory());
    std::cout<<"PASS independent rollback intent, first-barrier failure, discarded unflushed payload\n";
}

void rotate(Image& image) {
    Home home;
    Interrupt disk(image);
    U64 file=0;
    constexpr U64 block=1024*1024;
    // Distinct pages make a stale digest or a reordered batch observable.
    Bytes payload(2*block+17*pageBytes,71);
    for(U64 i=0;i<payload.size();i+=pageBytes)put64(payload,i,i/pageBytes);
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
        // Probe both sides of the 1 MiB validation boundaries and the
        // last byte of a partial batch. A rejected checkpoint must be retryable.
        for(U64 offset:std::array<U64,7>{0,10*65536,block-1,block,
                                         2*block-1,2*block,payload.size()-1}) {
            auto marker=translate(v.fs().g,m,offset).physical;
            auto saved=disk.get(marker,1);
            CHECK(saved[0]==payload[offset]);
            disk.write(marker,Bytes{uint8_t(saved[0]^1)});
            REJECT(EIO,log.checkpoint());
            CHECK(log.hasHistory());
            disk.write(marker,saved);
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
        CHECK(v.fs().get(v.fs().open(file).need(dataType),payload.size())==payload);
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
        earlyIntent(image);
        for(int i:{1,2})replacedIntent(image,i);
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
        std::cout<<"28 interruption points, torn writes, wrong MAC, checkpoint, 7 damage probes across 1 MiB boundaries, damaged committed payload, clean restart OK\n";
    }catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<"\n";return 1;}
}
