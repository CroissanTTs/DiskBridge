// SPDX-License-Identifier: MIT
#include "appledouble.hpp"
#include "interruption.hpp"
#include "ledger.hpp"
using namespace db;
namespace {
constexpr auto doc=u"演示.pdf";
constexpr auto side=u"._演示.pdf";
const Bytes pdf(66053,0x56);

// All writes land in memory. Fail before each publication barrier or after
// the first sector of each 4 KiB page, including inside a coalesced write.
struct Cut:RAMChanges {
    using RAMChanges::RAMChanges;
    int left=-1;
    bool stop(){return left>=0 && left--==0;}
    void write(U64 at,View input)override {
        for(size_t offset=0;offset<input.size();offset+=pageBytes){
            if(!stop())continue;
            RAMChanges::write(at,input.first(std::min(input.size(),offset+512)));
            fail(EIO,"simulated torn write");
        }
        RAMChanges::write(at,input);
    }
    void sync()override{if(stop())fail(EIO,"simulated barrier failure");}
};

struct Sample:RAMChanges {
    U64 folder=0,owner=0,ref=0;
    Bytes docInfo,sideInfo;
    Sample(Image& image,View raw,bool packed):RAMChanges(image) {
        Observer log;
        Writer w(*this,log);w.start();
        folder=w.create(w.root(),u"子目录",true);
        for(int i=0;i<17;++i)w.create(folder,decode("file-"+std::to_string(i)),false);
        owner=w.create(folder,doc,false);
        w.write(owner,0,pdf);
        ref=w.create(folder,side,false);
        w.write(ref,0,raw);
        docInfo=w.fs().open(owner).need(si).value;
        sideInfo=w.fs().open(ref).need(si).value;
        if(packed){
            AppleDouble a;a.created(ref,folder,owner);
            a.pack(w);
        }
        w.finish();
    }
    void verify(const Inspector& fs,View raw,bool packed) const {
        auto dir=fs.open(folder);
        auto main=fs.open(owner);
        CHECK(fs.lookup(dir,doc).ref==owner && fs.get(main.need(dataType))==pdf);
        CHECK(main.need(si).value==docInfo);
        auto metadata=AppleDouble::load(fs,main);
        CHECK(bool(metadata)==packed);
        if(packed){
            REJECT(ENOENT,fs.lookup(dir,side));
            CHECK(metadata->info==sideInfo && same(metadata->data,raw));
        }else{
            CHECK(!main.find(dataType,AppleDouble::stream));
            auto e=fs.lookup(dir,side);
            auto r=fs.open(e.ref);
            CHECK(r.need(si).value==sideInfo && r.need(filename).value==e.key);
            CHECK(same(fs.get(r.need(dataType)),raw));
        }
    }
};

template<class Change,class Verify>
int everyCut(Media& initial,Change change,Verify verify) {
    Inspector beforeTest(initial);
    verify(beforeTest,false);
    auto freeBefore=audit(beforeTest).free;
    for(int cut=0;cut<160;++cut){
        Cut disk(initial);
        Home home;
        bool success=false;
        {
            Ledger ledger(home.folder,disk);
            CHECK(!ledger.recover().adoptDirty);
            Writer w(disk,ledger);
            w.start();
            disk.left=cut;
            try{
                change(w);
                w.sync();
                success=true;
            }catch(const Fault& fault){
                if(fault.number!=EIO || disk.left!=-1 || !w.failed())throw;
            }
        }
        disk.left=-1;
        auto before=disk.diff;
        CHECK(Ledger::review(home.folder,disk) && before==disk.diff);
        {
            Ledger ledger(home.folder,disk);
            auto recovery=ledger.recover();
            CHECK(recovery.adoptDirty);
            Writer w(disk,ledger);w.start();
            verify(w.fs(),success);
            if(!success)CHECK(w.freeCount()==freeBefore);
            w.finish();
            CHECK(!ledger.hasHistory());
            Inspector independent(disk);
            CHECK(!independent.dirty() && audit(independent).free==w.freeCount());
            verify(independent,success);
        }
        if(success){
            CHECK(cut>2);
            return cut;
        }
    }
    fail(EIO,"unbounded metadata publication");
}

int exercise(Image& image,View raw,bool packed) {
    Sample initial(image,raw,packed);
    return everyCut(initial,[&](Writer& w){
        AppleDouble store;
        if(packed){
            auto real=store.writable(w,AppleDouble::id(initial.owner));
            CHECK(real==store.physical(AppleDouble::id(initial.owner)));
        }else{
            store.created(initial.ref,initial.folder,initial.owner);
            store.pack(w);
        }
    },[&](const Inspector& fs,bool success){initial.verify(fs,raw,success?!packed:packed);});
}

// Advertise no spare cluster in the memory overlay. Neither conversion may
// depend on first freeing the only good copy of the metadata.
void noSpace(Image& image,View raw,bool packed) {
    Sample disk(image,raw,packed);
    Observer log;
    Inspector fs(disk);
    auto bitmap=fs.slot(6).need(dataType);
    Bytes full(bitmap.size(),0xff);
    Stage prepare(disk,log);
    prepare.start();
    mappedWrite(prepare,fs.g,bitmap,0,full);
    prepare.accept();
    prepare.flush();
    Writer w(disk,log);
    CHECK(w.freeCount()==0);
    w.start();
    AppleDouble store;
    if(packed){
        auto handle=AppleDouble::id(disk.owner);
        REJECT(ENOSPC,store.writable(w,handle));
        CHECK(store.physical(handle)==handle);
    }else{
        store.created(disk.ref,disk.folder,disk.owner);
        store.pack(w);
    }
    CHECK(w.active() && w.freeCount()==0);
    w.finish();
    Inspector reopened(disk);
    CHECK(!reopened.dirty() && audit(reopened).free==0);
    disk.verify(reopened,raw,packed);
}

// Add a Windows 8.3 alias without changing the seed image. An alias is not
// a second document. The writer must still verify both directory keys.
void addAlias(RAMChanges& disk) {
    Observer log;
    Stage edit(disk,log);
    Inspector fs(edit);
    Pool pool(edit,fs,audit(fs));
    auto folder=fs.slot(5);
    auto entries=fs.directory(folder);
    auto id=fs.lookup(folder,u"old.pdf").ref;
    auto file=fs.open(id);
    CHECK(file.links()==1);
    auto primary=file.need(filename).value;
    put8(primary,65,1);
    file.need(filename).setValue(primary);
    for(auto& e:entries)if(e.ref==id)e.key=primary;
    constexpr std::u16string_view shortName=u"OLD~1.PDF";
    auto alias=primary;
    alias.resize(66+shortName.size()*2);
    put8(alias,64,shortName.size());put8(alias,65,2);
    putName(alias,66,shortName);
    file.insert(newResident(filename,{},alias));
    put16(file.prefix,18,2);
    entries.push_back({id,alias});
    edit.start();pool.begin();
    writeTree(fs,edit,pool,folder,entries);
    for(auto r:{&file,&folder}){
        auto bytes=r->wire(fs.g);
        auto at=mul(r->index,fs.g.record);
        mappedWrite(edit,fs.g,fs.mft.need(dataType),at,bytes);
        // On large-cluster volumes the root directory belongs to $MFTMirr.
        if(r->index<fs.mirrorCount())edit.write(add(mul(fs.g.mirror,fs.g.cluster),at),bytes);
    }
    edit.accept();pool.accept();edit.flush();
}

int replaceDownload(Media& image,bool alias,bool duplicate,bool mixed) {
    constexpr auto origin=u"Zone.Identifier";
    Inspector fs(image);
    auto folder=fs.slot(5);
    auto saved=fs.lookup(folder,u"old.pdf").ref;
    auto draft=fs.lookup(folder,u"draft.pdf").ref;
    auto before=fs.open(saved);
    auto after=fs.open(draft);
    auto mark=fs.get(before.need(dataType,origin));
    CHECK(!mark.empty() && bool(after.find(dataType,origin))==duplicate);
    if(duplicate)CHECK(fs.get(after.need(dataType,origin))==mark);
    auto metadata=mixed?fs.get(before.need(dataType,macStream)):Bytes{};
    if(mixed)CHECK(xattrs(fs,before).contains("org.example"));
    auto checkMac=[&](const Inspector& view,const Record& file,bool present){
        CHECK(bool(file.find(dataType,macStream))==(mixed && present));
        if(mixed && present)CHECK(view.get(file.need(dataType,macStream))==metadata);
    };
    checkMac(fs,before,true);
    checkMac(fs,after,duplicate);
    return everyCut(image,[&](Writer& w){
        w.move(w.root(),u"draft.pdf",draft,w.root(),u"old.pdf",saved);
    },[&](const Inspector& current,bool success){
        auto root=current.slot(5);
        auto id=current.lookup(root,u"old.pdf").ref;
        CHECK(id==(success?draft:saved));
        auto file=current.open(id);
        CHECK(file.dosPair()==alias);
        if(alias){
            auto entries=current.directory(root);
            CHECK(std::count_if(entries.begin(),entries.end(),[&](auto& e){
                return e.ref==id && e.space()==2 && e.name()==u"OLD~1.PDF";
            })==1);
        }
        CHECK(current.get(file.need(dataType,origin))==mark);
        checkMac(current,file,true);
        CHECK(current.get(file.need(dataType))==fs.get((success?after:before).need(dataType)));
        if(success){
            REJECT(ENOENT,current.lookup(root,u"draft.pdf"));
        }else{
            CHECK(current.lookup(root,u"draft.pdf").ref==draft);
            auto original=current.open(draft);
            CHECK(bool(original.find(dataType,origin))==duplicate);
            if(duplicate)CHECK(current.get(original.need(dataType,origin))==mark);
            checkMac(current,original,duplicate);
            CHECK(current.get(original.need(dataType))==fs.get(after.need(dataType)));
        }
    });
}
}

int main(int argc,char** argv)try{
    if((argc==2 || argc==3) && (std::string_view(argv[1])=="--origin" ||
                   std::string_view(argv[1])=="--duplicate")){
        Image image("origin.img");
        bool duplicate=std::string_view(argv[1])=="--duplicate";
        bool mixed=argc==3;
        CHECK(!mixed || std::string_view(argv[2])=="--mixed");
        auto transfer=replaceDownload(image,false,duplicate,mixed);
        RAMChanges windows(image);
        addAlias(windows);
        auto alias=replaceDownload(windows,true,duplicate,mixed);
        std::cout<<"PASS origin="<<transfer<<" alias="<<alias<<" duplicate="<<duplicate<<" mixed="<<mixed
                 <<" interrupted replacements and complete streams\n";
        return 0;
    }
    CHECK(argc==1);
    Image image("base.img"),fixture("companion.bin");
    CHECK(fixture.capacity()<=AppleDouble::limit);
    auto bytes=fixture.get(0,fixture.capacity());
    CHECK(AppleDouble::supported(bytes));
    if(bytes.size()==AppleDouble::limit){
        noSpace(image,bytes,false);
        noSpace(image,bytes,true);
        std::cout<<"PASS no spare cluster during packing and expansion\n";
    }
    auto seal=exercise(image,bytes,false);
    auto expand=exercise(image,bytes,true);
    std::cout<<"PASS bytes="<<bytes.size()<<" packing="<<seal<<" expansion="<<expand
             <<" interrupted publications; verified complete payload, metadata, times and allocation\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<std::endl;return 1;}
