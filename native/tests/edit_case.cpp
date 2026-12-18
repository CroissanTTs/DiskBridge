#include "writer.hpp"
#include "test_device.hpp"
using namespace db;
static void publish(RAMChanges& disk,const char* name){
    auto fd=open(name,O_CREAT|O_EXCL|O_NOFOLLOW|O_RDWR,0600);
    CHECK(fd>=0 && disk.capacity()<=1024ull*1024*1024);
    CHECK(ftruncate(fd,off_t(disk.capacity()))==0);
    for(U64 pos=0;pos<disk.capacity();) {
        U64 n=std::min<U64>(1024*1024,disk.capacity()-pos);
        Bytes bytes=disk.base.get(pos,n);
        if(std::any_of(bytes.begin(),bytes.end(),[](auto c){return c!=0;}))
            CHECK(pwrite(fd,bytes.data(),n,off_t(pos))==ssize_t(n));
        pos+=n;
    }
    for(auto& [pos,bytes]:disk.diff)
        CHECK(pwrite(fd,bytes.data(),bytes.size(),off_t(pos))==ssize_t(bytes.size()));
    CHECK(fsync(fd)==0 && close(fd)==0);
}
int main(int argc,char** argv){
    CHECK(argc==2 || argc==3);
    try {
        Image image(argv[1]);RAMChanges disk(image);Observer witness;
        Writer v(disk,witness);
        U64 root=v.root();
        auto initialFlags=v.fs().flags;
        CHECK(disk.diff.empty());
        REJECT(EROFS,v.create(root,u"too soon",false));
        v.start();
        CHECK((Inspector(disk).flags&1u)!=0);
        for(auto bad:{u"NUL.txt",u"foo\\bar",u"a:b",u"foo.",u" ",u"bad?",u".",u"..",u"CON"})
            REJECT(EINVAL,v.create(root,bad,false));
        auto f=v.create(root,u"Hello 🏝",true);
        auto doc=v.create(f,u"转移记录.txt",false);
        REJECT(EEXIST,v.create(root,u"hELLO 🏝",true));
        REJECT(ENOTDIR,v.create(doc,u"x",false));
        CHECK(v.fs().lookup(v.fs().open(root),u"hello 🏝").ref==f);
        auto bin=v.create(f,u"Movie.bin",false);
        Bytes data(3*1024*1024+37);
        for(size_t j=0;j<data.size();++j)data[j]=uint8_t(j*197+j/71);
        v.write(doc,0,Bytes{'h','e','l','l','o'});
        v.write(bin,0,View(data).first(1024*1024));
        v.write(bin,1024*1024,View(data).subspan(1024*1024));
        Bytes patch(83,0x81);
        v.write(bin,4091,patch);
        copyIn(data,4091,patch);
        Bytes read(data.size());
        CHECK(v.fs().readFile(v.fs().open(bin),0,read)==read.size() && read==data);
        v.sync();
        v.resize(bin,1201);
        v.resize(bin,11001);
        data.resize(1201);data.resize(11001,0);
        CHECK(v.fs().readFile(v.fs().open(bin),0,read)==11001 && same(View(read).first(11001),data));
        v.write(bin,20000,Bytes{4,5,6});data.resize(20000);data.insert(data.end(),{4,5,6});
        // Keep a remapped stream in the published clone so the independent
        // NTFS reader must follow its prefix, replacement and suffix runs.
        auto large=v.create(f,u"existing.bin",false);
        constexpr U64 unit=256*1024;
        v.write(large,0,Bytes(4*unit,44));
        v.sync();
        auto previous=v.fs().open(large).need(dataType);
        v.write(large,unit-1,Bytes(2*unit+2,221));
        v.sync();
        CHECK(translate(v.fs().g,previous,unit).physical!=
              translate(v.fs().g,v.fs().open(large).need(dataType),unit).physical);
        auto logs=v.create(root,u".fseventsd",true);
        CHECK((read32(v.fs().open(logs).need(si).value,32)&2u)!=0);
        auto grand=v.create(f,u"Empty",true);
        for(int n=0;n<125;++n){
            auto item=v.create(grand,decode("item-"+std::to_string(n)+".txt"),false);
            v.write(item,0,Bytes(50+n,uint8_t(n)));
        }
        v.finish();
        Inspector after(disk);
        CHECK(after.flags==initialFlags);
        auto checked=audit(after);
        CHECK(checked.free==v.freeCount());
        CHECK(after.get(after.open(doc).need(dataType))==Bytes({'h','e','l','l','o'}));
        CHECK(after.get(after.open(bin).need(dataType))==data);
        CHECK(after.directory(after.open(grand)).size()==125);
        CHECK(witness.saves==witness.completions && witness.saves>=3);
        if(argc==3)publish(disk,argv[2]);
        std::cout<<"NTFS create, append, resize, partial overwrite, growing MFT and 125 children OK\n";
    }catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<"\n";return 1;}
}
