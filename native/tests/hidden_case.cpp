// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "interruption.hpp"
#include "ledger.hpp"
using namespace db;

void hidden(const Inspector& fs,U64 parent,std::u16string_view name,bool value,bool folder=true,
            bool system=false) {
    auto e=fs.lookup(fs.open(parent),name);
    auto r=fs.open(e.ref);
    auto attr=read32(r.need(si).value,32);
    CHECK(bool(attr&2)==value && (attr&32) && bool(attr&4)==system);
    CHECK(r.directory()==folder);
    const auto flags=read32(e.key,56);
    CHECK(bool(flags&2)==value && bool(flags&0x10000000)==folder && bool(flags&4)==system);
    CHECK(r.need(filename).value==e.key);
}

void protectedMetadata(const Inspector& fs,U64 parent,std::u16string_view name) {
    hidden(fs,parent,name,true,false,true);
}

// macOS AppleDouble v2. A FinderInfo entry followed by a resource fork.
Bytes companion() {
    Bytes data(4096);
    auto word=[&](unsigned at,unsigned n){
        for(unsigned j=0;j<4;++j)data[at+j]=std::uint8_t(n>>(24-8*j));
    };
    word(0,0x00051607);word(4,0x00020000);
    copyText(data,8,"Mac OS X        ");
    data[25]=2;
    word(26,9);word(30,50);word(34,3760);
    word(38,2);word(42,3810);word(46,286);
    word(84,0x41545452);word(92,3810);word(96,120);
    return data;
}

void metadata(Writer& v,U64 parent) {
    auto bytes=companion();
    auto name=u"._DiskBridge-PDF-Test.pdf";
    auto doc=v.create(parent,u"DiskBridge-PDF-Test.pdf",false);
    v.write(doc,0,Bytes(1680,42));
    auto side=v.create(parent,name,false);
    hidden(v.fs(),parent,name,false,false);
    v.write(side,0,bytes);
    protectedMetadata(v.fs(),parent,name);
    hidden(v.fs(),parent,u"DiskBridge-PDF-Test.pdf",false,false);
    auto staged=v.create(v.root(),u"draft.meta",false);
    v.write(staged,0,bytes);
    hidden(v.fs(),v.root(),u"draft.meta",false,false);
    v.move(v.root(),u"draft.meta",staged,parent,name,side);
    protectedMetadata(v.fs(),parent,name);
    // Transfer in pieces. An incomplete table or missing payload is insufficient.
    auto split=v.create(parent,u"._图像.png",false);
    v.write(split,0,View(bytes).first(24));
    hidden(v.fs(),parent,u"._图像.png",false,false);
    v.write(split,24,View(bytes).subspan(24,96));
    hidden(v.fs(),parent,u"._图像.png",false,false);
    v.write(split,120,View(bytes).subspan(120));
    protectedMetadata(v.fs(),parent,u"._图像.png");
    // Ordinary user files can have the same prefix, extension and size.
    auto normal=v.create(parent,u"._工程.pdf",false);
    v.write(normal,0,Bytes(4096,65));
    for(auto pos:{3,5,25,29,33,35,41,45,49}){
        auto invalid=bytes;
        invalid[pos]^=0xff;
        v.write(normal,0,invalid);
        hidden(v.fs(),parent,u"._工程.pdf",false,false);
    }
    v.create(parent,u"._directory",true);
    hidden(v.fs(),parent,u"._directory",false);
}

// A Bud1 header with an in-bounds allocator block. Never use a user's store.
Bytes store() {
    Bytes bytes(6148);
    bytes[3]=1;copyText(bytes,4,"Bud1");
    bytes[10]=bytes[18]=16;bytes[14]=8;
    return bytes;
}

void lifecycle(Image& source) {
    RAMChanges disk(source);
    Observer log;
    Writer seed(disk,log);seed.start();
    auto dir=seed.create(seed.root(),u"Finder",true);
    for(std::u16string_view name:{u"._文稿.pdf",u".DS_Store",u"._.DS_Store"}){
        auto file=seed.create(dir,name,false);
        seed.write(file,0,name==u".DS_Store"?store():companion());
        protectedMetadata(seed.fs(),dir,name);
    }
    seed.finish();
    Writer v(disk,log);v.start();
    for(std::u16string_view name:{u"._文稿.pdf",u".DS_Store",u"._.DS_Store"}){
        auto id=v.fs().lookup(v.fs().open(dir),name).ref;
        const auto bytes=name==u".DS_Store"?store():companion();
        v.write(id,bytes.size()-1,Bytes{23});
        v.setXattr(id,"com.apple.FinderInfo",Bytes(32),1);
        v.setTimes(id,UINT64_MAX,fileTimeNow(),UINT64_MAX,UINT64_MAX);
        protectedMetadata(v.fs(),dir,name);
        auto draft=v.create(v.root(),u"stage",false);
        v.write(draft,0,bytes);
        v.move(v.root(),u"stage",draft,dir,name,id);
        protectedMetadata(v.fs(),dir,name);
        CHECK(xattrs(v.fs(),v.fs().open(draft)).at("com.apple.FinderInfo")==Bytes(32));
        v.move(dir,name,draft,dir,u"ordinary.bin",0);
        hidden(v.fs(),dir,u"ordinary.bin",false,false);
        CHECK(v.fs().get(v.fs().open(draft).need(dataType))==bytes);
        v.move(dir,u"ordinary.bin",draft,dir,name,0);
        protectedMetadata(v.fs(),dir,name);
        FileChanges show;show.hidden=2;
        v.update(draft,show);
        hidden(v.fs(),dir,name,false,false);
        v.write(draft,0,bytes);
        protectedMetadata(v.fs(),dir,name);
        v.resize(draft,0);
        hidden(v.fs(),dir,name,name!=u"._文稿.pdf",false);
        v.write(draft,0,bytes);
        protectedMetadata(v.fs(),dir,name);
        v.remove(dir,name,draft);
    }
    // Changing the content or name must not leave a user document protected.
    auto item=v.create(dir,u"._edit",false);
    v.write(item,0,companion());
    v.write(item,0,Bytes{1});
    hidden(v.fs(),dir,u"._edit",false,false);
    FileChanges manual;manual.hidden=1;v.update(item,manual);
    v.write(item,0,companion());
    protectedMetadata(v.fs(),dir,u"._edit");
    v.move(dir,u"._edit",item,dir,u"private.txt",0);
    hidden(v.fs(),dir,u"private.txt",true,false);
    v.finish();
    Inspector fs(disk);audit(fs);
    CHECK(!fs.dirty() && fs.directory(fs.open(dir)).size()==1);
    CHECK(fs.get(fs.open(item).need(dataType))==companion());
}
// Model existing Windows attributes without giving the production writer a
// way to set SYSTEM on demand. Only the private memory overlay is writable.
void externalChange(RAMChanges& disk,U64 parent,U64 id,const std::function<void(Record&)>& change){
    Observer log;
    Stage edit(disk,log);
    Inspector fs(edit);
    Pool pool(edit,fs,audit(fs));
    auto dir=fs.open(parent),file=fs.open(id);
    auto entries=fs.directory(dir);
    change(file);
    unsigned hits=0;
    for(auto& entry:entries)if(entry.ref==id){
        entry.key=file.need(filename).value;
        ++hits;
    }
    CHECK(hits==1);
    edit.start();pool.begin();
    writeTree(fs,edit,pool,dir,entries);
    for(auto r:{&file,&dir})
        mappedWrite(edit,fs.g,fs.mft.need(dataType),r->index*fs.g.record,r->wire(fs.g));
    edit.accept();pool.accept();edit.flush();
}

void flags(Record& file,unsigned bits) {
    for(auto& a:file.attrs)if(a.type==si || a.type==filename){
        auto data=a.value;
        put32(data,a.type==si?32:56,32|bits);
        a.setValue(std::move(data));
    }
}

void protections(Image& source){
    RAMChanges base(source);
    Observer log;
    Writer seed(base,log);seed.start();
    auto dir=seed.create(seed.root(),u"Protection",true);
    auto doc=seed.create(dir,u"p.pdf",false);
    auto draft=seed.create(dir,u"draft",false);
    auto name=u"._p.pdf";
    auto id=seed.create(dir,name,false);
    const Bytes body(541,13),foreign(9,0x2a);
    seed.write(doc,0,body);seed.write(draft,0,companion());
    seed.write(id,0,companion());seed.finish();
    // A preexisting SYSTEM file is protected even if its bytes pass the
    // AppleDouble parser. A damaged stamp or extra protection is not a grant.
    for(int mode:{0,1,2,3,4,5,6}){
        RAMChanges disk(static_cast<Media&>(base));
        externalChange(disk,dir,id,[&](Record& r){
            auto& stamp=r.need(dataType,finderStream);
            CHECK(!stamp.external && stamp.size()==24);
            if(mode==0)r.erase(dataType,finderStream);
            if(mode==1)flags(r,7); // READONLY in addition to HIDDEN + SYSTEM.
            if(mode==2)flags(r,4); // Missing HIDDEN.
            if(mode==3 || mode==4){
                auto bytes=stamp.value;
                put64(bytes,mode==3?8:16,draft);
                stamp.setValue(std::move(bytes));
            }
            if(mode==5)stamp.setValue(Bytes(3));
            if(mode==6){
                auto key=r.need(filename).value;
                put32(key,56,34);
                r.need(filename).setValue(std::move(key));
            }
        });
        Writer v(disk,log);v.start();
        FileChanges show;show.hidden=2;
        REJECT(EACCES,v.update(id,show));
        REJECT(EACCES,v.setXattr(id,"org.example",Bytes{1},1));
        REJECT(EACCES,v.write(id,0,body));
        REJECT(EACCES,v.resize(id,0));
        REJECT(EACCES,v.move(dir,name,id,dir,u"ordinary",0));
        REJECT(EACCES,v.move(dir,u"draft",draft,dir,name,id));
        REJECT(EACCES,v.remove(dir,name,id));
        v.finish();
        Inspector fs(disk);audit(fs);
        CHECK(!fs.dirty() && fs.lookup(fs.open(dir),name).ref==id);
        CHECK(fs.get(fs.open(doc).need(dataType))==body);
        for(auto ref:{id,draft})CHECK(fs.get(fs.open(ref).need(dataType))==companion());
    }
    // An earlier hidden-only sidecar is upgraded on edit, never on a read.
    // A collision, including case-only spelling, must leave the foreign stream intact.
    for(std::u16string other:{u"",u"diskbridge.finder.v1",u"DiskBridge.Finder.v1",u"Other.Data"}){
        RAMChanges disk(static_cast<Media&>(base));
        externalChange(disk,dir,id,[&](Record& r){
            r.erase(dataType,finderStream);flags(r,2);
            if(!other.empty())r.insert(newResident(dataType,other,foreign));
        });
        Writer v(disk,log);v.start();
        hidden(v.fs(),dir,name,true,false);
        v.write(id,80,Bytes{2});
        if(other.empty())protectedMetadata(v.fs(),dir,name);
        else{
            hidden(v.fs(),dir,name,true,false);
            CHECK(v.fs().open(id).need(dataType,other).value==foreign);
            REJECT(ENOTSUP,v.move(dir,u"draft",draft,dir,name,id));
        }
        v.finish();
        Inspector fs(disk);audit(fs);
        CHECK(!fs.dirty() && fs.get(fs.open(doc).need(dataType))==body);
    }

    // A fully occupied MFT record must not spill an existing resident
    // attribute or fail a save just to add the optional marker.
    const auto g=Inspector(base).g;
    auto fill=[&](Record& r){
        r.insert(newResident(dataType,macStream,{}));
        auto remaining=g.record-read32(r.wire(g),24);
        CHECK(remaining>=16);
        Bytes attrs(remaining);
        copyText(attrs,0,"DBXA");put16(attrs,4,1);put16(attrs,6,1);
        put16(attrs,8,2);put32(attrs,10,remaining-16);copyText(attrs,14,"db");
        r.need(dataType,macStream).setValue(std::move(attrs));
        CHECK(read32(r.wire(g),24)==g.record);
    };
    {
        // A subsequent rename can exhaust the space used by an existing
        // marker. Relinquish SYSTEM before moving an unrelated stream.
        RAMChanges disk(static_cast<Media&>(base));
        externalChange(disk,dir,id,fill);
        Writer edit(disk,log);edit.start();
        auto old=xattrs(edit.fs(),edit.fs().open(id));
        auto longer=u"._a-longer-name.pdf";
        edit.move(dir,name,id,dir,longer,0);
        hidden(edit.fs(),dir,longer,true,false);
        auto renamed=edit.fs().open(id);
        CHECK(!renamed.find(dataType,finderStream) && !renamed.need(dataType,macStream).external);
        CHECK(xattrs(edit.fs(),renamed)==old);
        edit.finish();
    }
    externalChange(base,dir,id,[&](Record& r){
        r.erase(dataType,finderStream);flags(r,2);
        fill(r);
    });
    Writer v(base,log);v.start();
    const auto before=xattrs(v.fs(),v.fs().open(id));
    const auto free=v.freeCount();
    v.write(id,80,Bytes{2});
    hidden(v.fs(),dir,name,true,false);
    auto file=v.fs().open(id);
    CHECK(!file.find(dataType,finderStream) && !file.need(dataType,macStream).external);
    CHECK(v.freeCount()==free && xattrs(v.fs(),file)==before);
    v.setXattr(id,"db",std::nullopt,0);
    v.write(id,80,Bytes{1});
    protectedMetadata(v.fs(),dir,name);
    v.finish();
    Inspector final(base);audit(final);
    CHECK(!final.dirty() && final.get(final.open(doc).need(dataType))==body);
}
// A partial physical write must never leave the SYSTEM bit without its
// marker, or the old marker on the replacement document.
void recovery(Image& source){
    const auto name=u"._saved.pdf";
    auto newer=companion();newer.back()=43;
    unsigned interrupted=0;
    enum class Edit { promote, demote, replace };
    for(auto op:{Edit::promote,Edit::demote,Edit::replace}){
        RAMChanges base(source);
        Observer log;
        Writer seed(base,log);seed.start();
        const auto dir=seed.create(seed.root(),u"Recovery",true);
        const auto old=seed.create(dir,name,false),draft=seed.create(dir,u"stage",false);
        seed.write(old,0,companion());seed.write(draft,0,newer);
        if(op==Edit::promote){
            FileChanges show;show.hidden=2;seed.update(old,show);
        }
        seed.finish();
        for(int step=0;;++step){
            CHECK(step<64);
            Home home;
            Interrupt disk(static_cast<Media&>(base));
            bool done=false;
            {
                Ledger ledger(home.folder,disk);CHECK(!ledger.recover().adoptDirty);
                Writer w(disk,ledger);w.start();
                disk.until=step;disk.split=true;
                try{
                    if(op==Edit::replace)w.move(dir,u"stage",draft,dir,name,old);
                    else if(op==Edit::demote)w.resize(old,0);
                    else w.write(old,0,newer);
                    w.sync();done=true;
                }catch(const Fault& f){CHECK(f.number==EIO);}
            }
            disk.until=-1;
            Ledger ledger(home.folder,disk);
            auto state=ledger.recover();
            CHECK(state.adoptDirty && state.rolledBack==!done);
            Writer w(disk,ledger);w.start();w.finish();
            Inspector fs(disk);audit(fs);
            const auto id=fs.lookup(fs.open(dir),name).ref;
            CHECK(!fs.dirty() && id==(done && op==Edit::replace?draft:old));
            const bool marked=done?op!=Edit::demote:op!=Edit::promote;
            hidden(fs,dir,name,marked,false,marked);
            auto file=fs.open(id);
            CHECK(bool(file.find(dataType,finderStream))==marked);
            CHECK(fs.get(file.need(dataType))==(!done?companion():op==Edit::demote?Bytes{}:newer));
            if(done && op==Edit::replace)REJECT(ENOENT,fs.lookup(fs.open(dir),u"stage"));
            else CHECK(fs.get(fs.open(draft).need(dataType))==newer);
            if(done){CHECK(step>0);break;}
            ++interrupted;
        }
    }
    std::cout<<"Recovered Finder protection transitions after "<<interrupted<<" interruptions\n";
}

int main(int argc,char** argv)try{
    CHECK(argc==2);
    Image source(argv[1]);
    lifecycle(source);
    protections(source);
    recovery(source);
    RAMChanges disk(source);
    Observer log;
    Writer v(disk,log);v.start();
    auto root=v.root();
    auto logs=v.create(root,u".fseventsd",true);
    auto child=v.create(root,u".private",true);
    v.create(child,u".fseventsd",true);
    v.sync();
    hidden(v.fs(),root,u".fseventsd",true);
    hidden(v.fs(),root,u".private",false);
    hidden(v.fs(),child,u".fseventsd",false);
    auto original=v.fs().open(logs).need(si).value;
    FileChanges change;
    change.hidden=2;v.update(logs,change);
    hidden(v.fs(),root,u".fseventsd",false);
    change.hidden=1;v.update(logs,change);
    change.hidden=3;REJECT(EINVAL,v.update(logs,change));
    change.hidden=1;REJECT(EPERM,v.update(root,change));
    auto updated=v.fs().open(logs).need(si).value;
    CHECK(same(slice(original,24,original.size()-24),slice(updated,24,updated.size()-24)));
    auto note=v.create(logs,u"README-DiskBridge.txt",false);
    v.write(note,0,Bytes(1234,4));
    // Same-named directories and lookalikes must not acquire hidden flags.
    auto controls=v.create(child,u"Controls",true);
    metadata(v,child);
    for(auto name:{u".DS_Store",u"._.DS_Store"}){
        v.create(controls,name,true);
        hidden(v.fs(),controls,name,false);
        auto id=v.create(child,name,false);
        hidden(v.fs(),child,name,true,false);
        // Emulate a visible file from an earlier release. Reads leave it alone.
        FileChanges show;
        show.hidden=2;
        v.update(id,show);
        hidden(v.fs(),child,name,false,false);
        // A metadata-only edit does not rewrite the directory index.
        v.setXattr(id,"com.apple.FinderInfo",Bytes(32,0),1);
        auto unchanged=v.fs().open(id);
        CHECK(!(read32(unchanged.need(si).value,32)&2));
        CHECK(!(read32(unchanged.need(filename).value,56)&2));
        CHECK(!(read32(v.fs().lookup(v.fs().open(child),name).key,56)&2));
        v.write(id,0,Bytes(64,7));
        hidden(v.fs(),child,name,true,false);
        auto draft=v.create(root,u"Finder.tmp",false);
        v.write(draft,0,Bytes(4167,11));
        v.move(root,u"Finder.tmp",draft,child,name,id);
        hidden(v.fs(),child,name,true,false);
    }
    // NTFS cannot create differently cased spellings in the same directory.
    auto separate=v.create(controls,u"Case",true);
    v.create(separate,u".ds_store",false);
    hidden(v.fs(),separate,u".ds_store",false,false);
    for(auto name:{u".DS_Store.bak",u"1._.DS_Store",u"._.DS_Store.tmp",
                   u"._photo.jpg",u".gitignore",u"文稿.pdf"}){
        auto id=v.create(child,name,false);
        v.write(id,0,Bytes(64,8));
        hidden(v.fs(),child,name,false,false);
    }
    v.finish();
    Inspector checkDisk(disk);
    audit(checkDisk);
    hidden(checkDisk,root,u".fseventsd",true);
    for(auto name:{u".DS_Store",u"._.DS_Store"}){
        hidden(checkDisk,child,name,true,false);
        auto id=checkDisk.lookup(checkDisk.open(child),name).ref;
        CHECK(checkDisk.get(checkDisk.open(id).need(dataType))==Bytes(4167,11));
        hidden(checkDisk,controls,name,false);
    }
    hidden(checkDisk,child,u"._photo.jpg",false,false);
    for(auto name:{u"._DiskBridge-PDF-Test.pdf",u"._图像.png"}){
        protectedMetadata(checkDisk,child,name);
        auto id=checkDisk.lookup(checkDisk.open(child),name).ref;
        CHECK(checkDisk.get(checkDisk.open(id).need(dataType))==companion());
    }
    hidden(checkDisk,child,u"DiskBridge-PDF-Test.pdf",false,false);
    hidden(checkDisk,child,u"._工程.pdf",false,false);
    CHECK(checkDisk.get(checkDisk.open(note).need(dataType))==Bytes(1234,4));
    std::cout<<"Finder H+S, protected files, record pressure, directory keys and remount OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
