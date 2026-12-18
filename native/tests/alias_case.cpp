// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "ledger.hpp"
#include "interruption.hpp"
using namespace db;
namespace {
constexpr auto longName=u"Word_副本.docx";
constexpr auto shortName=u"WORD_~1.DOC";
enum class Type { valid, reversed, hardLink, missingKey, wrongParent, wrongKey, orphan, falseRef };
struct Fixture:RAMChanges {
    U64 folder,id;
    Observer log;
    explicit Fixture(Image& source,Type type,bool large=false):RAMChanges(source) {
        Writer w(*this,log);w.start();
        folder=w.create(w.root(),u"Docs",true);
        if(large)for(int i=0;i<54;++i)w.create(folder,decode("Word-"+std::to_string(i)),false);
        id=w.create(folder,longName,false);
        w.write(id,0,Bytes(4096,87));w.finish();
        Stage edit(*this,log);
        Inspector fs(edit);
        Pool pool(edit,fs,audit(fs));
        auto file=fs.open(id),dir=fs.open(folder);
        auto entries=fs.directory(dir);
        auto alias=file.need(filename).value;
        auto len=std::char_traits<char16_t>::length(shortName);
        alias.resize(66+2*len);
        put8(alias,64,len);put8(alias,65,type==Type::hardLink?1:2);
        putName(alias,66,shortName);
        if(type==Type::wrongParent)put64(alias,0,w.root());
        file.insert(newResident(filename,{},alias));
        put16(file.prefix,18,type==Type::orphan?1:2);
        if(type==Type::reversed){
            auto it=std::find_if(file.attrs.begin(),file.attrs.end(),[](auto& a){return a.type==filename;});
            std::iter_swap(it,it+1);
        }
        if(type==Type::wrongKey)put8(alias,65,1);
        if(type!=Type::missingKey)entries.push_back({type==Type::falseRef?folder:id,alias});
        edit.start();pool.begin();
        writeTree(fs,edit,pool,dir,entries);
        for(auto r:{&file,&dir})mappedWrite(edit,fs.g,fs.mft.need(dataType),r->index*fs.g.record,r->wire(fs.g));
        edit.accept();pool.accept();edit.flush();
    }
};
void verify(const Inspector& fs,U64 dir,U64 ref,const Bytes& bytes) {
    auto item=fs.open(ref);
    CHECK(item.links()==2 && fs.get(item.need(dataType))==bytes);
    auto parent=fs.open(dir);
    auto entries=fs.directory(parent);
    CHECK(fs.lookup(parent,longName).ref==ref);
    REJECT(ENOENT,fs.lookup(parent,shortName));
    unsigned found=0;
    for(auto& e:entries)if(e.ref==ref){
        CHECK((e.space()==1 && e.name()==longName) || (e.space()==2 && e.name()==shortName));
        CHECK(std::count_if(item.attrs.begin(),item.attrs.end(),[&](auto& a){
            return a.type==filename && a.value==e.key;
        })==1);
        CHECK(read64(e.key,48)==bytes.size());
        ++found;
    }
    CHECK(found==2);
}
void positive(Image& source,Type type,bool large) {
    Fixture disk(source,type,large);
    auto id=disk.id,folder=disk.folder;
    Home home;Ledger journal(home.folder,disk);journal.recover();
    Writer w(disk,journal);w.start();
    verify(w.fs(),folder,id,Bytes(4096,87));
    w.resize(id,0);
    Bytes data(256*1024,34);
    w.write(id,0,data);w.sync();
    w.setXattr(id,"org.example",Bytes{42},0);
    w.setTimes(id,UINT64_MAX,132987000123456789ull,UINT64_MAX,UINT64_MAX);
    verify(w.fs(),folder,id,data);
    data.assign(data.size(),65);
    w.write(id,0,data);w.sync();
    verify(Inspector(disk),folder,id,data);
    auto tmp=w.create(folder,u"temp.tmp",false);
    w.write(tmp,0,Bytes(8000,97));
    w.move(folder,u"temp.tmp",tmp,folder,longName,id);
    w.sync();
    REJECT(ESTALE,w.fs().open(id));
    verify(w.fs(),folder,tmp,Bytes(8000,97));
    w.move(folder,longName,tmp,w.root(),u"New.docx",0);
    CHECK(w.fs().open(tmp).links()==1);
    for(auto& e:w.fs().directory(w.fs().open(folder)))CHECK(e.ref!=tmp);
    w.remove(w.root(),u"New.docx",tmp);w.finish();
    Inspector fs(disk);
    CHECK(audit(fs).free==w.freeCount());
    Fixture target(source,type,large);
    Writer del(target,target.log);del.start();
    del.remove(target.folder,longName,target.id);del.finish();
    Inspector checked(target);
    audit(checked);
    for(auto& e:checked.directory(checked.open(target.folder)))CHECK(e.ref!=target.id);
}
void negative(Image& source,Type type) {
    Fixture disk(source,type);
    Writer w(disk,disk.log);
    w.start();auto before=disk.diff;
    auto reject=[&](auto fn){
        bool denied=false;
        try{fn();}catch(const Fault& e){denied=e.number==ENOTSUP || e.number==EIO ||
            e.number==ESTALE || e.number==EPERM;}
        CHECK(denied);
        w.sync();
        CHECK(disk.diff==before);
    };
    reject([&]{w.write(disk.id,0,Bytes{99});});
    reject([&]{w.remove(disk.folder,longName,disk.id);});
    reject([&]{w.move(disk.folder,longName,disk.id,w.root(),u"Moved",0);});
    reject([&]{w.setXattr(disk.id,"test",Bytes{65},0);});
    w.finish();
}
}
int main(int argc,char** argv)try{
    CHECK(argc==2);Image src(argv[1]);
    for(auto kind:{Type::valid,Type::reversed})
        for(auto large:{false,true})positive(src,kind,large);
    for(auto kind:{Type::hardLink,Type::missingKey,Type::wrongParent,Type::wrongKey,Type::orphan,Type::falseRef})
        negative(src,kind);
    std::cout<<"Win32 and DOS keys, both orders, resize, write, safe replace, move and delete, hard-link refusal OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
