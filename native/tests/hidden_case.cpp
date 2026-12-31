// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "test_device.hpp"
using namespace db;

void hidden(const Inspector& fs,U64 parent,std::u16string_view name,bool value,bool folder=true) {
    auto e=fs.lookup(fs.open(parent),name);
    auto r=fs.open(e.ref);
    auto attr=read32(r.need(si).value,32);
    CHECK(bool(attr&2)==value && (attr&32) && !(attr&4));
    CHECK(r.directory()==folder);
    const auto flags=read32(e.key,56);
    CHECK(bool(flags&2)==value && bool(flags&0x10000000)==folder && !(flags&4));
    CHECK(r.need(filename).value==e.key);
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
    hidden(v.fs(),parent,name,true,false);
    hidden(v.fs(),parent,u"DiskBridge-PDF-Test.pdf",false,false);
    auto staged=v.create(v.root(),u"draft.meta",false);
    v.write(staged,0,bytes);
    hidden(v.fs(),v.root(),u"draft.meta",false,false);
    v.move(v.root(),u"draft.meta",staged,parent,name,side);
    hidden(v.fs(),parent,name,true,false);
    // Transfer in pieces. An incomplete table or missing payload is insufficient.
    auto split=v.create(parent,u"._图像.png",false);
    v.write(split,0,View(bytes).first(24));
    hidden(v.fs(),parent,u"._图像.png",false,false);
    v.write(split,24,View(bytes).subspan(24,96));
    hidden(v.fs(),parent,u"._图像.png",false,false);
    v.write(split,120,View(bytes).subspan(120));
    hidden(v.fs(),parent,u"._图像.png",true,false);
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
int main(int argc,char** argv)try{
    CHECK(argc==2);
    Image source(argv[1]);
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
        hidden(checkDisk,child,name,true,false);
        auto id=checkDisk.lookup(checkDisk.open(child),name).ref;
        CHECK(checkDisk.get(checkDisk.open(id).need(dataType))==companion());
    }
    hidden(checkDisk,child,u"DiskBridge-PDF-Test.pdf",false,false);
    hidden(checkDisk,child,u"._工程.pdf",false,false);
    CHECK(checkDisk.get(checkDisk.open(note).need(dataType))==Bytes(1234,4));
    std::cout<<"Scoped hidden flag, resident and external directory keys and remount OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
