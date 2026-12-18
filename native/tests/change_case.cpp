#include "writer.hpp"
#include "test_device.hpp"
#include <set>
using namespace db;
int main(int argc,char** argv){
    CHECK(argc==2);
    try {
        Image image(argv[1]); RAMChanges disk(image);Observer capture;
        Writer v(disk,capture);
        v.start();
        auto root=v.root();
        auto a=v.create(root,u"first",true);
        auto b=v.create(root,u"second",true);
        auto child=v.create(a,u"test.bin",false);
        auto sub=v.create(a,u"sub",true);
        auto f=v.create(b,u"f",false);
        Bytes sample(70000,123);
        v.write(child,0,sample);
        v.sync();
        REJECT(ENOTEMPTY,v.remove(root,u"first",a));
        REJECT(EINVAL,v.move(root,u"first",a,sub,u"descendant",0));
        REJECT(ESTALE,v.remove(a,u"sub",child));
        REJECT(EEXIST,v.move(a,u"test.bin",child,b,u"F",0));
        REJECT(ESTALE,v.move(a,u"test.bin",child,b,u"F",sub));
        v.move(a,u"test.bin",child,a,u"Test.BIN",0);
        CHECK(v.fs().lookup(v.fs().open(a),u"test.bin").name()==u"Test.BIN");
        v.move(a,u"Test.BIN",child,b,u"f",f);
        REJECT(ESTALE,v.fs().open(f));
        REJECT(ENOENT,v.fs().lookup(v.fs().open(a),u"Test.BIN"));
        CHECK(v.fs().get(v.fs().open(child).need(dataType))==sample);
        auto next=v.create(b,u"next",false);
        CHECK(refIndex(next)==refIndex(f) && refSerial(next)!=refSerial(f));
        REJECT(ESTALE,v.write(f,0,sample));
        v.move(a,u"sub",sub,b,u"sub",0);
        v.remove(root,u"first",a);
        v.remove(b,u"sub",sub);
        v.setTimes(child,123,0,234,345);
        auto info=v.fs().open(child).need(si).value;
        CHECK(read64(info,0)==123 && read64(info,8)==0 && read64(info,16)==234 && read64(info,24)==345);
        v.setXattr(child,"com.apple.FinderInfo",Bytes(32,2),1);
        REJECT(EEXIST,v.setXattr(child,"com.apple.FinderInfo",Bytes{},1));
        REJECT(ENOATTR,v.setXattr(child,"nonexistent",Bytes{},2));
        v.setXattr(child,"com.apple.ResourceFork",Bytes(8037,5),0);
        v.setXattr(child,"com.apple.metadata:_kMDItemUserTags",Bytes(32,3),0);
        CHECK(xattrs(v.fs(),v.fs().open(child)).size()==3);
        v.setXattr(child,"com.apple.FinderInfo",std::nullopt,0);
        auto crowded=v.create(b,u"crowded.bin",false);
        Bytes crowdedTags(470,0x04);
        v.setXattr(crowded,"org.test.tags",crowdedTags,1);
        v.write(crowded,0,Bytes(20000,0x67));
        auto directory=v.create(b,u"album",true);
        std::vector<U64> keys;
        for(unsigned i=0;i<290;++i)
            keys.push_back(v.create(directory,decode("report-"+std::to_string(1000+i)+".txt"),false));
        v.sync();
        // Updating a key must not repack unrelated pages, including when a
        // promoted key lives in a branch, the folder grows or a rename fails.
        auto pages=[&]{
            return v.fs().get(v.fs().open(directory).need(indexStore,directoryTree));
        };
        auto prior=pages();
        CHECK(prior.size()>=v.fs().g.index*2);
        auto leaf=keys.front();
        v.write(leaf,0,Bytes(8000,31));
        auto changed=pages();
        size_t differences=0;
        for(U64 pos=0;pos<prior.size();pos+=v.fs().g.index)
            if(!same(slice(prior,pos,v.fs().g.index),slice(changed,pos,v.fs().g.index)))++differences;
        CHECK(differences==1);
        for(unsigned i=0;i<keys.size();++i)
            v.write(keys[i],0,Bytes(100+i,19));
        auto owner=v.fs().open(directory);
        for(auto& e:v.fs().directory(owner))
            CHECK(e.key==v.fs().open(e.ref).need(filename).value);
        v.move(directory,u"report-1000.txt",leaf,directory,u"renamed",0);
        v.write(leaf,350,Bytes(1000,91));
        v.create(directory,u"middle",false);
        v.write(leaf,175,Bytes(3,42));
        CHECK(v.fs().lookup(v.fs().open(directory),u"renamed").key==v.fs().open(leaf).need(filename).value);
        v.finish();
        Inspector fs(disk);
        CHECK(fs.get(fs.open(crowded).need(dataType))==Bytes(20000,0x67));
        CHECK(xattrs(fs,fs.open(crowded)).at("org.test.tags")==crowdedTags);
        auto found=fs.lookup(fs.open(b),u"f").ref;
        CHECK(found==child);
        auto attrs=xattrs(fs,fs.open(found));
        CHECK(attrs.size()==2 && attrs.at("com.apple.ResourceFork")==Bytes(8037,5));
        CHECK(fs.get(fs.open(found).need(dataType))==sample);
        CHECK(audit(fs).free==v.freeCount());
        std::cout<<"rename collisions, cycles, delete, replacement, stale refs, dates, named stream metadata OK\n";
    }catch(const Fault& e){std::cerr<<e.what()<<" "<<e.number<<"\n";return 2;}
}
