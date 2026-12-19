// SPDX-License-Identifier: MIT
#include "ledger.hpp"
#include "writer.hpp"
#include "interruption.hpp"
#include <fstream>

using namespace db;
namespace path=std::filesystem;
namespace {
constexpr U64 MiB=1024*1024;
struct Count:Interrupt {
    using Interrupt::Interrupt;
    U64 bytes=0;
    void read(U64 pos,Out out)override{bytes+=out.size();Interrupt::read(pos,out);}
};

path::path session(const Home& home) {
    for(const auto& f:path::directory_iterator(home.folder))
        if(path::is_directory(f))return f.path()/"session";
    fail(EIO,"missing test session");
}
U64 historySize(const Home& home){
    U64 size=0;
    for(const auto& f:path::directory_iterator(session(home)))size+=f.file_size();
    return size;
}

// Force automatic maintenance with legitimate idempotent before/after
// images. Keep the fixture small and never open a source image for writing.
void pressure(Ledger& log,Media& disk,const Home& home) {
    Pages pages;
    for(U64 at=0;at<4*MiB;at+=pageBytes) {
        auto& p=pages[at];
        disk.read(at,p.before);p.after=p.before;
    }
    for(int i=0;i<8;++i) {
        log.prepare(pages,{},{});log.confirm();
    }
    CHECK(historySize(home)>=64*MiB);
}

// The intent is rollback-only. It may be published while the controller
// finishes the fresh payload. A failed first barrier must leave every
// visible sector untouched. A failed second one must not confirm the host
// batch. In both cases the previous generation must reopen byte for byte.
void interruptedBarrier(Image& base,int point,bool stream){
    Home home;
    struct Probe:Interrupt {
        using Interrupt::Interrupt;
        path::path folder;
        bool armed=false,firstFinished=false;
        int number=0,stop=0,visibleWrites=0;
        void write(U64 at,View data)override{
            if(armed){
                check(firstFinished && number==1 && path::exists(folder/"pending") &&
                      !path::exists(folder/"building"),EIO,"visible write before protection");
                ++visibleWrites;
            }
            Interrupt::write(at,data);
        }
        void sync()override{
            if(!armed)return;
            ++number;
            check((number==1 && !visibleWrites && !firstFinished) ||
                  (number==2 && firstFinished && visibleWrites && path::exists(folder/"pending") &&
                   !path::exists(folder/"building")),EIO,"unexpected publication order");
            if(number==stop)fail(ENXIO,"injected sync error");
            firstFinished=true;
        }
    } disk(base);
    Bytes stable(MiB,0x32);
    U64 id=0;
    {
        Ledger log(home.folder,disk);log.recover();Writer w(disk,log);w.start();
        id=w.create(w.root(),u"fenced.dat",false);
        w.write(id,0,stable);w.sync();
        disk.folder=session(home);
        auto committed=[&]{
            std::map<std::string,Digest> files;
            for(auto& file:path::directory_iterator(disk.folder)){
                auto name=file.path().filename().string();
                if(name=="pending")continue;
                CHECK(name.size()==17 && name.front()=='b');
                std::ifstream f(file.path(),std::ios::binary);
                Bytes wire(file.file_size());
                f.read(reinterpret_cast<char*>(wire.data()),std::streamsize(wire.size()));
                CHECK(f.good());
                files.emplace(name,digest(wire));
            }
            return files;
        };
        auto prior=committed();
        w.write(id,0,Bytes(stream?MiB:pageBytes,0x51));
        auto staged=disk.diff;
        disk.stop=point;disk.armed=true;
        bool hit=false;
        try{w.sync();}catch(const Fault& e){if(e.number!=ENXIO)throw;hit=true;}
        CHECK(hit && disk.number==point && w.failed());
        CHECK(disk.firstFinished==(point==2) && (disk.visibleWrites>0)==(point==2));
        CHECK((staged==disk.diff)==(point==1));
        CHECK(path::exists(disk.folder/"pending") && !path::exists(disk.folder/"building"));
        CHECK(!prior.empty() && committed()==prior);
        disk.armed=false;
        if(point==1){
            Inspector visible(disk);
            CHECK(visible.get(visible.open(id).need(dataType),stable.size())==stable);
        }
    }
    auto intact=disk.diff;
    CHECK(Ledger::review(home.folder,disk));
    CHECK(intact==disk.diff);
    Ledger next(home.folder,disk);auto proof=next.recover();
    CHECK(proof.adoptDirty && proof.rolledBack);
    Writer reopened(disk,next);reopened.start();
    CHECK(reopened.fs().get(reopened.fs().open(id).need(dataType),stable.size())==stable);
    reopened.finish();CHECK(!next.hasHistory());
}

// A compacted or reopened chain must still protect neighbours between
// maintenance passes, even when an edit touches only one byte.
void damagedEdit(Image& base,bool reopen,bool patch) {
    Home home;Count disk(base);
    Bytes payload(2*MiB,0x71);
    U64 id=0,physical=0;
    {
        auto log=std::make_unique<Ledger>(home.folder,disk);log->recover();
        auto w=std::make_unique<Writer>(disk,*log);w->start();
        id=w->create(w->root(),u"keep.bin",false);w->write(id,0,payload);w->sync();
        w->write(id,MiB,Bytes{0x12});payload[MiB]=0x12;w->sync();
        U64 offset=patch?MiB:MiB+3*pageBytes;
        if(reopen){
            w.reset();log.reset();
            log=std::make_unique<Ledger>(home.folder,disk);CHECK(log->recover().adoptDirty);
            w=std::make_unique<Writer>(disk,*log);w->start();
        }
        physical=translate(w->fs().g,w->fs().open(id).need(dataType),offset+7).physical;
        disk.write(physical,Bytes{0xfe});
        auto old=historySize(home);
        w->write(id,offset+19,Bytes{0x23});
        bool rejected=false;
        try{w->sync();}catch(const Fault& e){if(e.number!=EIO)throw;rejected=true;}
        check(rejected && w->failed(),EIO,"ordinary save incorporated corrupted neighbour");
        CHECK(historySize(home)==old && !path::exists(session(home)/"pending"));
        CHECK(disk.get(physical,1)==Bytes{0xfe});
    }
    REJECT(EIO,Ledger::review(home.folder,disk));
    disk.write(physical,Bytes{0x71});
    Ledger clean(home.folder,disk);CHECK(clean.recover().adoptDirty);
    Writer verified(disk,clean);verified.start();
    CHECK(verified.fs().get(verified.fs().open(id).need(dataType),payload.size())==payload);
    verified.finish();
}

void exercise(Image& base){
    Home home;Count disk(base);
    U64 id=0,free=0;
    Bytes data(5*MiB+17*pageBytes,57);
    for(U64 pos=0;pos<data.size();pos+=pageBytes)put64(data,pos,pos/pageBytes);
    std::vector<U64> probes;
    {
        Ledger log(home.folder,disk);log.recover();
        Writer w(disk,log);w.start();
        id=w.create(w.root(),u"editing.dat",false);
        w.write(id,0,data);
        w.sync();free=w.freeCount();
        // Replacement retires the middle of an earlier run, leaving two
        // live neighbours. A small unaligned edit replaces just two pages.
        for(auto [at,n]:{std::pair{2*MiB,MiB},std::pair{MiB-123,U64(500)}}) {
            Bytes patch(n,117);copyIn(data,at,patch);
            w.write(id,at,patch);w.sync();
        }
        auto map=w.fs().open(id).need(dataType);
        for(U64 at:std::array<U64,9>{0,MiB-1,MiB,2*MiB-1,2*MiB,3*MiB-1,3*MiB,4*MiB,data.size()-1})
            probes.push_back(translate(w.fs().g,map,at).physical);
        pressure(log,disk,home);
        // A previous payload page is already damaged BEFORE a small edit.
        // The old generation must not be replaced with a new, authenticated
        // hash which silently includes the bad neighbour.
        const auto pos=probes[3]-pageBytes+1;
        const auto previous=disk.get(pos,pageBytes);
        auto corrupted=previous;corrupted[11]^=0x61;
        disk.write(pos,corrupted);
        Pages changes;
        auto& page=changes[pos];
        copyIn(page.before,0,corrupted);page.after=page.before;
        page.after[55]^=1;
        auto previousBytes=historySize(home);
        bool refused=false;
        try{log.prepare(changes,{},{});}catch(const Fault& e){if(e.number!=EIO)throw;refused=true;}
        check(refused,EIO,"corrupt neighbour accepted during rotation");
        CHECK(!path::exists(session(home)/"pending") && historySize(home)==previousBytes);
        disk.write(pos,previous);
        disk.bytes=0;
        w.write(id,4*MiB+71,Bytes{0x93});data[4*MiB+71]=0x93;
        w.sync();
        std::cout<<"Automatic rotation read "<<disk.bytes<<" bytes, local session "<<historySize(home)<<std::endl;
        check(disk.bytes<MiB,EIO,"automatic rotation reread file payload");
        CHECK(historySize(home)<MiB);
        CHECK(w.freeCount()==free);
        CHECK(w.fs().get(w.fs().open(id).need(dataType),data.size())==data);
        // Recovery and an explicit checkpoint must verify every remaining
        // checksum, including both surviving sides of the original run.
        log.verifyCommitted();
        for(auto pos:probes){
            auto saved=disk.get(pos,1);
            disk.write(pos,Bytes{uint8_t(saved[0]^1)});
            REJECT(EIO,log.verifyCommitted());
            REJECT(EIO,log.checkpoint());
            disk.write(pos,saved);
        }
        // A crash during the next metadata update must restore the last
        // acknowledged bytes, including the edits made before rotation.
        w.write(id,313,Bytes{0xfa});disk.until=0;disk.split=true;
        REJECT(EIO,w.sync());
    }
    disk.until=-1;disk.split=false;
    auto files=session(home);
    CHECK(path::exists(files/"pending"));
    auto stable=disk.diff;
    CHECK(Ledger::review(home.folder,disk));
    CHECK(stable==disk.diff);
    // Damaged packed history must not authorize a rollback.
    auto name=files/"b0000000000000000";
    std::fstream f(name,std::ios::in|std::ios::out|std::ios::binary);
    char old;f.seekg(-1,std::ios::end);f.read(&old,1);CHECK(f.good());
    auto replace=[&](char c){f.seekp(-1,std::ios::end);f.put(c);f.flush();CHECK(f.good());};
    replace(char(old^1));
    REJECT(EIO,Ledger::review(home.folder,disk));
    {Ledger bad(home.folder,disk);REJECT(EIO,bad.recover());}
    CHECK(stable==disk.diff);replace(old);f.close();
    {
        Ledger log(home.folder,disk);auto recovered=log.recover();
        CHECK(recovered.adoptDirty && recovered.rolledBack && recovered.verified>=data.size()/pageBytes);
        Writer w(disk,log);w.start();
        CHECK(w.fs().get(w.fs().open(id).need(dataType),data.size())==data);
        CHECK(w.freeCount()==free);w.finish();CHECK(!log.hasHistory());
    }
    Inspector closed(disk);
    CHECK(!closed.dirty() && audit(closed).free==free);
    CHECK(closed.get(closed.open(id).need(dataType),data.size())==data);
}
}
int main(int argc,char** argv)try{
    CHECK(argc==2);Image image(argv[1]);
    for(bool stream:{false,true})for(int point:{1,2})interruptedBarrier(image,point,stream);
    for(bool reopen:{false,true})for(bool patch:{false,true})damagedEdit(image,reopen,patch);
    exercise(image);
    std::cout<<"Both barriers, live checksums, split extents, 9 damage probes, altered log, torn write and rollback OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
