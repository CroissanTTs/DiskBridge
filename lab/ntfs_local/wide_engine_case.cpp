// SPDX-License-Identifier: MIT
// Exercise the real Writer and Inspector against a read-only NTFS fixture.
// Physical data pages store exact, checked synthesis IDs. RAMChanges holds
// the metadata. The observer has no real disk barriers. Never report speed.
#include "test_device.hpp"
#include "writer.hpp"
#include "wide.hpp"
#include "channel.hpp"
#include "ledger.hpp"
#include "interruption.hpp"
#include <mutex>
#ifdef DISKBRIDGE_QUEUE_TRIAL
#include "../../native/transport/trial_queue.hpp"
#endif
#include <algorithm>
#include <array>
#include <set>
#include <map>
#include <sys/resource.h>
using namespace db;
namespace {
constexpr U64 MiB=1ull<<20, GiB=1024*MiB, groupMiB=72;
void paint(Out page,uint32_t key) {
    CHECK(key && page.size()<=pageBytes);
    std::memset(page.data(),int((key*17+(key>>9)+(key>>22))%251),page.size());
    if(page.size()>=4)put32(page,0,key);
    if(page.size()>=8)put32(page,page.size()-4,~key);
}
void generate(Out dst,U64 code) {
    while(!dst.empty()){
        auto n=std::min<U64>(dst.size(),pageBytes);
        CHECK(code<=UINT32_MAX);
        paint(dst.first(n),uint32_t(code++));
        dst=dst.subspan(n);
    }
}
struct Stats {
    // Protected writes include metadata and pages changed in place.
    U64 calls=0,readBytes=0,small=0,repeated=0,protectedWrites=0,written=0,payload=0,syncs=0;
    std::set<U64> seen;
    void show(const char* name,unsigned pass)const {
        std::cout<<name<<" pass="<<pass<<" backing reads="<<calls<<" bytes="<<readBytes
                 <<" small="<<small<<" duplicate 4 KiB page="<<repeated<<" protected writes="<<protectedWrites
                 <<" stored bytes="<<written<<" stream bytes="<<payload<<" syncs="<<syncs<<std::endl;
    }
};
struct Model final:RAMChanges {
    // A sparse 4 MiB region needs one 32-bit key per 4 KiB data page.
    using Codes=std::array<uint32_t,1024>;
    std::vector<std::unique_ptr<Codes>> codes;
    Stats counts;
    explicit Model(Image& base):RAMChanges(base),codes(ceilDiv(base.capacity(),1024*pageBytes)){}
    uint32_t token(U64 at)const {
        auto page=at/pageBytes;
        const auto& group=codes.at(page/1024);
        return group?(*group)[page%1024]:0;
    }
    void mark(U64 at,uint32_t value) {
        auto page=at/pageBytes;
        auto& group=codes.at(page/1024);
        if(!group && !value)return;
        if(!group)group=std::make_unique<Codes>();
        (*group)[page%1024]=value;
    }
    void read(U64 at,Out dst) override {
        CHECK(within(capacity(),at,dst.size()));
        ++counts.calls;counts.readBytes+=dst.size();
        if(dst.size()<=pageBytes && at%pageBytes+dst.size()<=pageBytes){
            ++counts.small;
            if(!counts.seen.insert(at/pageBytes).second)++counts.repeated;
        }
        while(!dst.empty()){
            auto pos=at%pageBytes,n=std::min<U64>(pageBytes-pos,dst.size());
            auto key=token(at);
            if(!key)RAMChanges::read(at,dst.first(n));
            else if(n==pageBytes)paint(dst.first(n),key);
            else {
                Page page;
                paint(page,key);
                copyIn(dst,0,slice(page,pos,n));
            }
            at+=n;dst=dst.subspan(n);
        }
    }
    void writeNew(U64 at,View bytes) override {
        CHECK(!(at%pageBytes) && !(bytes.size()%pageBytes) && within(capacity(),at,bytes.size()));
        counts.payload+=bytes.size();
        Page expected;
        while(!bytes.empty()){
            auto key=read32(bytes,0);
            paint(expected,key);
            // Never substitute generated data until the full physical page matched.
            CHECK(!std::memcmp(bytes.data(),expected.data(),pageBytes));
            diff.erase(at);
            mark(at,key);
            bytes=bytes.subspan(pageBytes);at+=pageBytes;
        }
    }
    void write(U64 at,View bytes) override {
        CHECK(!(at%pageBytes) && !(bytes.size()%pageBytes));
        ++counts.protectedWrites;counts.written+=bytes.size();
        for(U64 i=0;i<bytes.size();i+=pageBytes)mark(at+i,0);
        RAMChanges::write(at,bytes);
    }
    void sync()override {++counts.syncs;}
};
// The Channel funnels new writes and published pages into Media::write.
// Route by the actual barrier phase; never infer the kind from file size.
// The model map is serialized because a real channel calls from workers.
struct QueuedModel final:Media {
    Model& disk;
    std::mutex mutex;
    bool publishing=false,tear=false,torn=false;
    explicit QueuedModel(Model& model):disk(model){}
    U64 capacity()const override{return disk.capacity();}
    void read(U64 at,Out out)override{
        std::lock_guard held(mutex);
        disk.read(at,out);
    }
    void write(U64 at,View data)override{
        std::lock_guard held(mutex);
        if(publishing && tear && !torn && data.size()==pageBytes){
            Page old;
            disk.read(at,old);
            size_t first=0,changed=0;
            for(size_t i=0;i<pageBytes;i+=512){
                if(!std::memcmp(data.data()+i,old.data()+i,512))continue;
                if(!changed++)first=i;
            }
            // Require an actual mix of old and new metadata sectors.
            if(changed>=2){
                CHECK(!disk.token(at));
                disk.RAMChanges::write(at+first,data.subspan(first,512));
                torn=true;
                fail(EIO,"simulated 512-byte partial publication");
            }
        }
        if(publishing)disk.write(at,data);
        else disk.writeNew(at,data);
    }
    void sync()override{
        std::lock_guard held(mutex);
        disk.sync();
        publishing=!publishing;
    }
};

// Keep conditionally compiled stress cases out of installed components. Use
// the real intent log in a private temporary directory, not the mock witness.
void interruptedOverwrite(Image& base) {
    namespace fs=std::filesystem;
    constexpr U64 length=64*GiB, step=groupMiB*MiB;
    constexpr U64 cut=length-length%step, generation=33554432ull;
    static_assert(length-cut==16*MiB);
    Home home;
    check(fs::space(home.folder).available>=1300*MiB,ENOSPC,"need 1300 MiB for the temporary intent log");
    Model disk(base);
    U64 ref=0,damaged=0,free=0;
    Bytes data(MiB),actual(MiB);
    auto submit=[&](Writer& writer,U64 from,U64 to,U64 version) {
        for(U64 at=from;at<to;at+=MiB){
            generate(data,1+version*generation+at/pageBytes);
            writer.write(ref,at,data);
        }
    };
    auto verify=[&](U64 committed){
        Inspector revived(disk);
        CHECK(audit(revived,revived.dirty()).free==free);
        auto entry=revived.lookup(revived.slot(5),u"overwrite.bin");
        CHECK(entry.ref==ref && read64(entry.key,48)==length);
        auto file=revived.open(ref);
        CHECK(file.need(dataType).size()==length);
        for(U64 at=0;at<length;at+=MiB){
            generate(data,1+(at<committed?generation:0)+at/pageBytes);
            CHECK(revived.readFile(file,at,actual)==MiB);
            CHECK(data==actual);
        }
    };
    {
        QueuedModel physical(disk);
        Channel pipeline(physical,6,true);
        Ledger log(home.folder,pipeline);
        CHECK(!log.recover().adoptDirty);
        Writer writer(pipeline,log);
        writer.start();
        ref=writer.create(writer.root(),u"overwrite.bin",false);
        writer.sync();
        for(unsigned pass=0;pass<2;++pass){
            U64 stop=pass?cut:length;
            for(U64 pos=0;pos<stop;pos+=step){
                submit(writer,pos,std::min(pos+step,stop),pass);
                writer.sync();
                CHECK(!physical.publishing && !writer.pending());
            }
            std::cout<<"PASS committed "<<stop/MiB<<" MiB, pass "<<pass<<std::endl;
        }
        free=writer.freeCount();
        const auto& view=writer.fs();
        damaged=translate(view.g,view.open(ref).need(dataType),4*GiB+pageBytes).physical;
        CHECK(disk.token(damaged)==1+generation+4*GiB/pageBytes+1);
        submit(writer,cut,length,1);
        physical.tear=true;
        REJECT(EIO,writer.sync());
        CHECK(physical.torn && physical.publishing && pipeline.failed() && writer.failed());
        REJECT(EIO,writer.finish());
        std::cout<<"PASS torn metadata sector rejected before final acknowledgement"<<std::endl;
    }
    // A bad payload in an earlier successful commit must stop recovery
    // BEFORE rollback. Restore only that simulated fault, then retry.
    {
        const auto before=disk.diff;
        const auto old=disk.token(damaged);
        disk.mark(damaged,old^1u);
        const auto writes=disk.counts.protectedWrites;
        Ledger damagedSession(home.folder,disk);
        REJECT(EIO,damagedSession.recover());
        CHECK(disk.diff==before && disk.counts.protectedWrites==writes && disk.token(damaged)==(old^1u));
        disk.mark(damaged,old);
        std::cout<<"PASS corruption beyond 4 GiB prevented rollback writes"<<std::endl;
    }
    Ledger recovery(home.folder,disk);
    auto proof=recovery.recover();
    CHECK(proof.adoptDirty && proof.rolledBack && proof.verified>=length/pageBytes);
    verify(cut);
    std::cout<<"PASS full 64 GiB recovery: new 65520 MiB prefix, old 16 MiB tail"<<std::endl;
    // Resume through a fresh writer. A caller must not treat a multi-group
    // in-place save as atomic merely because each group is recoverable.
    Writer resumed(disk,recovery);
    resumed.start();
    submit(resumed,cut,length,1);
    resumed.finish();
    CHECK(!recovery.hasHistory() && !Inspector(disk).flags);
    verify(length);
    std::cout<<"PASS retry, clean close and bytewise verification of 64 GiB"<<std::endl;
}
// Use exactly the same workload and byte oracle with the lightweight
// observer and with the production intent log. Only the latter can restart.
struct Corpus {
    static constexpr U64 generation=33554432ull,draftKey=1+2*generation;
    const U64 bytes;
    const bool project;
    std::vector<dbbench::Sample> files;
    std::map<std::string,U64> directories;
    Corpus(U64 total,bool mixed):bytes(total),project(mixed),files(dbbench::layout(total,mixed)){
        CHECK(files.size()==(project?(bytes>=16*GiB?380:94):1));
    }
    void verify(Model& disk,U64 free,unsigned pass,const dbbench::Sample* replaced=nullptr)const{
        Inspector durable(disk);
        Bytes input(MiB),output(MiB);
        CHECK(durable.dirty()==(replaced==nullptr));
        CHECK(audit(durable,durable.dirty()).free==free);
        U64 initial=1+pass*generation;
        U64 verified=0;
        for(const auto& f:files){
            auto parent=durable.open(directories.at(f.group));
            const auto entry=durable.lookup(parent,decode(f.name));
            CHECK(entry.ref==f.inode && read64(entry.key,48)==f.length);
            auto file=durable.open(f.inode);
            CHECK(file.need(dataType).size()==f.length);
            const U64 key=(&f==replaced)?draftKey:initial;
            for(U64 pos=0;pos<f.length;pos+=MiB){
                auto size=std::min<U64>(MiB,f.length-pos);
                generate(Out(input.data(),size),key+pos/pageBytes);
                CHECK(durable.readFile(file,pos,Out(output.data(),size))==size);
                CHECK(!std::memcmp(input.data(),output.data(),size));
                verified+=size;
            }
            initial+=ceilDiv(f.length,pageBytes);
        }
        CHECK(verified==bytes);
        std::cout<<"PASS "<<verified<<" generated bytes read via fresh Inspector, "<<files.size()
                 <<" expected file IDs and lengths"<<std::endl;
    }
    template<class Callback>
    void run(Model& disk,Writer& w,bool siblings,Callback committed){
        w.start();
        Bytes input(MiB);
        auto root=w.create(w.root(),u"工程",true);
        w.sync();
        for(unsigned pass=0;pass<2;++pass){
            disk.counts={};
            U64 initial=1+pass*generation;
            for(auto& f:files){
                auto& dir=directories[f.group];
                if(!pass) {
                    if(!dir){
                        dir=w.create(root,decode(f.group),true);
                        if(siblings)for(int i=0;i<96;i++)
                            w.create(dir,decode("earlier-"+std::to_string(i)),false);
                        w.sync();
                    }
                    disk.counts.seen.clear();
                    f.inode=w.create(dir,decode(f.name),false);
                    w.sync();
                }
                for(U64 pos=0,seq=0;pos<f.length;pos+=MiB){
                    auto size=std::min<U64>(MiB,f.length-pos);
                    db::Out data(input.data(),size);
                    generate(data,initial+pos/pageBytes);
                    disk.counts.seen.clear();
                    w.write(f.inode,pos,data);
                    if(++seq%groupMiB==0 || pos+size==f.length){
                        w.sync();
                        committed(!(seq%groupMiB) && size==MiB);
                    }
                }
                initial+=ceilDiv(f.length,pageBytes);
            }
            const auto stats=disk.counts;
            stats.show(project?"project":siblings?"directory":"single",pass);
            CHECK(stats.syncs>=files.size()*2 && !(stats.syncs&1u) && stats.payload>bytes*9/10);
            verify(disk,w.freeCount(),pass);
        }
    }
};
void exercise(Image& base,U64 bytes,bool project,bool siblings){
    Corpus corpus(bytes,project);
    Model disk(base);
    Observer log;
    QueuedModel physical(disk);
    Channel pipeline(physical,6,true);
    Writer w(pipeline,log);
#ifdef DISKBRIDGE_QUEUE_TRIAL
    local_ntfs::TestQueue queue;
    unsigned switches=0;
#endif
    corpus.run(disk,w,siblings,[&](bool full){
        CHECK(!physical.publishing && !w.pending());
#ifdef DISKBRIDGE_QUEUE_TRIAL
        // Synthetic times exercise all switches and a winning
        // profile. They have no meaning as device measurements.
        const U64 synthetic=queue.index()==9?70'000'000:90'000'000;
        if(full && queue.next(72,groupMiB*MiB,synthetic)){
            auto q=queue.choices[queue.index()];
            pipeline.trialQueue(q.depth,q.bytes,q.aligned);
            ++switches;
        }
#else
        (void)full;
#endif
    });
    w.finish();
#ifdef DISKBRIDGE_QUEUE_TRIAL
    if(bytes==64*GiB)CHECK(queue.done() && queue.index()==9 && switches>=25);
    std::cout<<"PASS queue changes between commits: "<<switches<<std::endl;
#else
    std::cout<<"PASS fixed 6-worker production queue"<<std::endl;
#endif
    CHECK(!physical.publishing && !pipeline.failed());
    Inspector final(disk);
    CHECK(!final.flags && audit(final).free==w.freeCount());
    rusage usage{};
    CHECK(!getrusage(RUSAGE_SELF,&usage));
    std::cout<<"PASS clean volume and bitmap. Peak process memory "<<usage.ru_maxrss/MiB<<" MiB"<<std::endl;
}
// Keep a durable draft and its original in a populated project. Crash in
// the rename after the full create/overwrite history, with no clean close.
void interruptedProject(Image& base,U64 bytes){
    Home home;
    const bool large=bytes==64*GiB;
    check(std::filesystem::space(home.folder).available>=(large?1300:128)*MiB,
          ENOSPC,"insufficient space for the project intent log");
    Model disk(base);
    Corpus corpus(bytes,true);
    auto& file=corpus.files.at(large?160:48);
    CHECK(file.group=="文档" && file.length==40971);
    const auto name=decode(file.name);
    constexpr auto draft=u"save-draft.tmp";
    Bytes replacement(file.length);
    generate(replacement,Corpus::draftKey);
    U64 parent=0,staged=0,free=0,entries=0;
    {
        QueuedModel physical(disk);
        Channel pipeline(physical,6,true);
        Ledger log(home.folder,pipeline);
        CHECK(!log.recover().adoptDirty);
        Writer w(pipeline,log);
        corpus.run(disk,w,false,[&](bool){CHECK(!physical.publishing && !w.pending());});
        parent=corpus.directories.at(file.group);
        staged=w.create(parent,draft,false);
        w.write(staged,0,replacement);
        w.sync();
        entries=w.fs().directory(w.fs().open(parent)).size();
        free=w.freeCount();
        CHECK(!physical.publishing && !w.pending());
        w.move(parent,draft,staged,parent,name,file.inode);
        physical.tear=true;
        REJECT(EIO,w.sync());
        CHECK(physical.torn && physical.publishing && pipeline.failed() && w.failed());
        REJECT(EIO,w.finish());
        std::cout<<"PASS interrupted project rename rejected before acknowledgement"<<std::endl;
    }
    Ledger recovery(home.folder,disk);
    auto proof=recovery.recover();
    CHECK(proof.adoptDirty && proof.rolledBack && proof.verified>=bytes/pageBytes);
    corpus.verify(disk,free,1);
    Writer resumed(disk,recovery);
    resumed.start();
    auto& fs=resumed.fs();
    const auto folder=fs.open(parent);
    CHECK(resumed.freeCount()==free && fs.directory(folder).size()==entries);
    CHECK(fs.lookup(folder,draft).ref==staged && fs.lookup(folder,name).ref==file.inode);
    CHECK(fs.get(fs.open(staged).need(dataType))==replacement);
    std::cout<<"PASS recovered both original and draft with all project files intact"<<std::endl;
    const auto original=file.inode;
    resumed.move(parent,draft,staged,parent,name,original);
    resumed.finish();
    Inspector final(disk);
    CHECK(!recovery.hasHistory() && !final.flags);
    CHECK(final.directory(final.open(parent)).size()+1==entries);
    REJECT(ENOENT,final.lookup(final.open(parent),draft));
    REJECT(ESTALE,final.open(original));
    file.inode=staged;
    corpus.verify(disk,resumed.freeCount(),1,&file);
    std::cout<<"PASS project save retry, one replaced ID, clean close and full readback"<<std::endl;
}
}
int main(int argc,char** argv)try{
    CHECK(argc==3);
    Image base(argv[1]);
    CHECK(base.capacity()==160*GiB);
    const std::string_view op=argv[2];
    if(op=="--small"){
        exercise(base,144*MiB,false,false);
        exercise(base,144*MiB,false,true);
        exercise(base,64*MiB,true,false);
    }else if(op=="--large")exercise(base,64*GiB,false,false);
    else if(op=="--engineering")exercise(base,64*GiB,true,false);
    else if(op=="--recovery")interruptedOverwrite(base);
    else if(op=="--project-recovery")interruptedProject(base,64*GiB);
    else if(op=="--small-project-recovery")interruptedProject(base,64*MiB);
    else return 64;
    return 0;
}catch(const Fault& e){std::cerr<<e.what()<<" errno="<<e.number<<std::endl;return 1;}
