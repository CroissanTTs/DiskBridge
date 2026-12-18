#include "inspect.hpp"
#include "check.hpp"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <map>
using namespace db;

class Input final: public Media {
    int fd;
    U64 length;
public:
    explicit Input(const char* path):fd(open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC)),length(0) {
        struct stat st{};
        CHECK(fd>=0 && fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size>=0);
        length=U64(st.st_size);
    }
    ~Input(){close(fd);}
    U64 capacity() const override{return length;}
    void read(U64 offset,Out dst) override {
        CHECK(within(length,offset,dst.size()));
        CHECK(pread(fd,dst.data(),dst.size(),off_t(offset))==ssize_t(dst.size()));
    }
};
static int run(int argc,char** argv) {
    CHECK(argc==2 || argc==3);
    Input disk(argv[1]);
    Inspector reader(disk);
    auto root=reader.slot(5);
    CHECK(root.live() && root.directory());
    CHECK(reader.version==0x301 && reader.flags==0);
    CHECK(encode(reader.label)=="BridgeSim");
    auto entries=reader.directory(root);
    size_t normal=0;
    for(auto& e:entries) {
        if(!e.user()) continue;
        ++normal;
        auto record=reader.open(e.ref);
        CHECK(reader.lookup(root,e.name()).ref==e.ref);
        CHECK(reader.belongs(record,root.reference(),e.name()));
        CHECK(!record.directory());
        const auto& a=record.need(dataType);
        Bytes dest(a.size(),0xfa);
        CHECK(reader.readFile(record,0,dest)==dest.size());
        auto name=encode(e.name());
        if(argc==3) {
            int i;
            if(name.starts_with("sample-")) i=std::stoi(name.substr(7))+4;
            else if(name.starts_with("资料 ")) i=0;
            else if(name=="long movie.bin") i=1;
            else if(name=="空白") i=2;
            else if(name=="测试📷.jpg") i=3;
            else fail(ENOENT,"unknown filename");
            Input origin((std::string(argv[2])+"/data"+std::to_string(i)).c_str());
            Bytes truth(origin.capacity());
            origin.read(0,truth);
            CHECK(truth==dest);
            if(dest.size()>1) {
                std::array<uint8_t,5> tail{};
                CHECK(reader.readFile(record,dest.size()-1,tail)==1 && tail[0]==dest.back());
            }
        }
        CHECK(reader.readFile(record,dest.size()+1,dest)==0);
    }
    CHECK(normal==(argc==3?45:0));
    if(normal) {
        auto id=reader.lookup(root,u"LONG MOVIE.BIN").ref;
        CHECK(reader.open(id).need(dataType).size()==1048653);
        REJECT(ESTALE,reader.open(id^(1ull<<48)));
    }
    REJECT(ENOENT,reader.lookup(root,u"no such file"));
    std::cout<<"NTFS 3.1, "<<reader.g.blocks<<" clusters, "<<entries.size()<<" keys, "<<normal<<" user files verified\n";
    return 0;
}
int main(int argc,char** argv) {
    try{return run(argc,argv);}
    catch(const Fault& f){std::cerr<<f.what()<<" ("<<f.number<<")\n";return 1;}
}
