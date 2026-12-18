#include "stage.hpp"
#include "check.hpp"
using namespace db;

struct Mock:Media {
    Bytes content=Bytes(64*4096,0x21);
    U64 capacity() const override {return content.size();}
    void read(U64 pos,Out dst) override {copyIn(dst,0,slice(content,pos,dst.size()));}
    void write(U64 pos,View src) override {
        if(pos<8192) CHECK(sealed);
        if(failDisk)fail(EIO,"write refused");
        copyIn(content,pos,src);
        writes++;
    }
    void sync() override {++barriers;}
    bool sealed=false,failDisk=false;
    int writes=0, barriers=0;
};
struct Capture:Witness {
    Mock& disk;
    int frames=0,acks=0;
    bool noSpace=false;
    explicit Capture(Mock& m):disk(m){}
    void prepare(const Pages& patches,const Receipts& receipts,const Releases&) override {
        CHECK(!disk.sealed && !patches.empty());
        CHECK(disk.barriers>=1);
        CHECK(receipts.size()==1 && receipts[0].base==12288);
        CHECK(receipts[0].hashes.size()==2);
        for(auto& [off,p]:patches) CHECK(same(p.before,slice(disk.content,off,p.before.size())));
        if(noSpace)fail(ENOSPC,"full host");
        disk.sealed=true;
        ++frames;
    }
    void confirm() override {CHECK(disk.sealed && disk.barriers>=2);disk.sealed=false;++acks;}
};

struct HashCheck:Witness {
    Mock& disk;
    bool prepared=false,confirmed=false;
    explicit HashCheck(Mock& d):disk(d){}
    void prepare(const Pages& edits,const Receipts& payload,const Releases&) override {
        CHECK(!prepared && !edits.empty() && payload.size()==1 && disk.barriers==1);
        auto& r=payload.front();
        CHECK(r.base==12288 && r.end()==disk.content.size());
        for(size_t i=0;i<r.hashes.size();++i)
            CHECK(r.hashes[i]==digest(slice(disk.content,r.base+i*pageBytes,pageBytes)));
        disk.sealed=prepared=true;
    }
    void confirm() override {CHECK(prepared && disk.barriers==2);confirmed=true;}
};
void exactReceipts() {
    Bytes page(pageBytes,25);
    std::array<Digest,2> out{};
    REJECT(EINVAL,digestPages(page,out));
    REJECT(EINVAL,digestPages(View(page).first(pageBytes-1),std::span(out).first(1)));
    digestPages(page,std::span(out).first(1));
    CHECK(out[0]==digest(page));
    for(size_t n:{1,31,32,33,63,64,65,71,97,255,1023,4096}){
        Mock disk;
        disk.content.resize(12288+n*pageBytes);
        HashCheck log(disk);
        Stage s(disk,log);
        Bytes bytes(n*pageBytes+19);
        for(size_t i=0;i<bytes.size();++i)bytes[i]=uint8_t(i^((i/pageBytes)*7)^(i>>16));
        s.start();
        s.write(0,Bytes{67});
        s.fresh(12288,View(bytes).subspan(19));
        s.accept();
        std::fill(bytes.begin(),bytes.end(),0);
        s.flush();
        CHECK(log.confirmed);
    }
}

int main(){
    exactReceipts();
    for(int fault=0;fault<3;++fault){
        Mock disk;Capture witness(disk);Stage s(disk,witness);
        REJECT(EPERM,s.write(5,Bytes{3}));
        s.start();
        s.write(4093,Bytes(8,0xaa));
        s.fresh(12288,Bytes(8192,0x42));
        s.accept();
        CHECK(s.get(4093,8)==Bytes(8,0xaa) && disk.content[4094]==0x21);
        CHECK(s.get(12288,8192)==Bytes(8192,0x42));
        s.start();
        s.write(4090,Bytes(12,0xbb));
        s.write(32000,Bytes(140,0x91));
        CHECK(s.get(4090,12)==Bytes(12,0xbb));
        s.cancel();
        CHECK(s.get(4093,8)==Bytes(8,0xaa));
        CHECK(s.get(32000,140)==Bytes(140,0x21));
        CHECK(s.pageCount()==2);
        s.start();
        REJECT(EINVAL,s.fresh(12289,Bytes(4096)));
        REJECT(EINVAL,s.fresh(12288,Bytes(2048)));
        REJECT(EIO,s.fresh(4096,Bytes(4096)));
        REJECT(EIO,s.fresh(16384,Bytes(4096)));
        s.cancel();
        witness.noSpace=fault==1;disk.failDisk=fault==2;
        if(fault){
            REJECT(fault==1?ENOSPC:EIO,s.flush());
            CHECK(witness.acks==0 && s.failed() && disk.content[4094]==0x21);
            REJECT(EIO,s.start());
            REJECT(EIO,s.flush());
        }else{
            s.flush();
            CHECK(!s.failed() && s.pageCount()==0 && witness.frames==1 && witness.acks==1);
            CHECK(disk.content[4094]==0xaa && disk.content[4095]==0xaa && disk.content[4096]==0xaa);
            CHECK(s.get(0,4093)==Bytes(4093,0x21));
        }
    }
    std::cout<<"savepoints, ordered barriers, exclusive first writes, sticky errors OK\n";
}
