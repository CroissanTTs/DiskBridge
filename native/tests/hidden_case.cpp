// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "test_device.hpp"
using namespace db;

void hidden(const Inspector& fs,U64 parent,std::u16string_view name,bool value) {
    auto e=fs.lookup(fs.open(parent),name);
    auto r=fs.open(e.ref);
    auto attr=read32(r.need(si).value,32);
    CHECK(bool(attr&2)==value && (attr&32) && !(attr&4));
    CHECK(bool(read32(e.key,56)&2)==value && (read32(e.key,56)&0x10000000));
    CHECK(r.need(filename).value==e.key);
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
    v.finish();
    Inspector checkDisk(disk);
    audit(checkDisk);
    hidden(checkDisk,root,u".fseventsd",true);
    CHECK(checkDisk.get(checkDisk.open(note).need(dataType))==Bytes(1234,4));
    std::cout<<"Scoped hidden flag, resident and external directory keys and remount OK\n";
}catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 1;}
