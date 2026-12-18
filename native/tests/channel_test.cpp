// SPDX-License-Identifier: MIT
#include "channel.hpp"
#include "stage.hpp"
#include "check.hpp"
#include <atomic>
#include <thread>
using namespace db;
constexpr size_t piece=1024*1024;
struct Artificial:Media{
    Bytes content=Bytes(32*piece);
    std::atomic<int> working{0},high{0},writes{0},reads{0},syncs{0};
    std::atomic<bool> failRead{false},failNextWrite{false};
    bool ordered=true;
    U64 capacity() const override{return content.size();}
    void delay(){
        auto current=++working;
        auto seen=high.load();
        while(current>seen && !high.compare_exchange_weak(seen,current)){}
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        --working;
    }
    void read(U64 pos,Out target) override{
        ++reads;delay();
        if(failRead.exchange(false))fail(EIO,"speculation failed");
        copyIn(target,0,slice(content,pos,target.size()));
    }
    void write(U64 pos,View input) override{
        ++writes;delay();
        if(failNextWrite.exchange(false))fail(EIO,"write failed");
        copyIn(content,pos,input);
    }
    void sync() override{
        if(working.load())ordered=false;
        ++syncs;
    }
};
int main(){
    {
        // A 256 KiB leading read may request at most one extra 1 MiB block.
        // Never read beyond an initialized run, or speculate on an isolated seek.
        Artificial sample;
        Channel link(sample,4);
        Bytes head(piece/4);
        link.readFile(0,Out(head).first(4096),8*piece,true);
        link.drain();
        link.readFile(piece,head,8*piece,false);
        link.drain();
        link.readFile(0,head,piece,true);
        link.drain();
        CHECK(sample.reads==3 && link.metrics().speculative==0);
        std::fill_n(sample.content.data()+head.size(),piece,0x42);
        link.readFile(0,head,8*piece,true);
        CHECK(link.metrics().speculative==piece);
        link.readFile(head.size(),head,8*piece);
        CHECK(link.metrics().hits==head.size() && head==Bytes(head.size(),0x42));
        link.sync();
        CHECK(sample.ordered && sample.working==0);
    }
    {
        // Overlap a full-size first read with a bounded 3 MiB window. A
        // short initialized extent must never expose the following blocks.
        Artificial full;
        Channel link(full,6);
        Bytes head(piece);
        for(size_t i=0;i<8;i++)std::fill_n(full.content.data()+i*piece,piece,uint8_t(i+1));
        link.readFile(piece,head,7*piece,true);
        CHECK(head==Bytes(piece,2) && link.metrics().speculative==3*piece);
        link.readFile(2*piece,head,7*piece);
        CHECK(head==Bytes(piece,3) && link.metrics().hits==piece);
        link.drain();
        CHECK(full.reads.load()==6);
        auto prior=link.metrics().speculative;
        link.readFile(piece,head,3*piece+4096,true);
        link.drain();
        CHECK(link.metrics().speculative-prior==piece);
        prior=link.metrics().speculative;
        link.readFile(piece,head,7*piece,false);
        link.drain();
        CHECK(prior==link.metrics().speculative);
    }
    Artificial raw;
    {
        Channel link(raw,4);
        for(int i=0;i<16;++i)link.writeNew(piece*i,Bytes(piece,uint8_t(i+1)));
        auto now=link.get(15*piece+8,901);
        CHECK(now==Bytes(901,16));
        link.sync();
        CHECK(raw.writes==16 && raw.high>=2 && raw.ordered && raw.syncs==1);
        Bytes dest(piece,0xcc);
        for(size_t i:{0,1,3,2,4,7,6,5,8,9,10,11,12,13,14,15}) {
            link.readFile(i*piece,dest,16*piece);
            CHECK(dest==Bytes(piece,uint8_t(i+1)));
        }
        CHECK(link.metrics().hits>=13*piece);
        CHECK(raw.reads<=18);
        link.readFile(0,dest,16*piece);
        link.readFile(piece,dest,16*piece);
        link.write(4*piece,Bytes(piece,0x44));
        link.readFile(4*piece,dest,16*piece);
        CHECK(dest==Bytes(piece,0x44));
        REJECT(EIO,link.readFile(31*piece,dest,31*piece+8));
        REJECT(EIO,link.writeNew(32*piece,Bytes(piece)));
        raw.failNextWrite=true;
        link.writeNew(17*piece,Bytes(piece,0x55));
        REJECT(EIO,link.sync());
        REJECT(EIO,link.write(4*piece,Bytes(1024)));
        CHECK(link.failed());
    }
    CHECK(raw.working.load()==0);
    {
        Channel link(raw,4);
        Bytes dest(piece);
        link.readFile(0,dest,4*piece);
        link.readFile(piece,dest,4*piece);
        link.write(9*piece,Bytes(4096));
        CHECK(raw.working.load()==0);
        // Unaligned tail fragments have to be split and reassembled exactly.
        link.readFile(100,dest,4*piece);
        CHECK(same(dest,slice(raw.content,100,piece)));
        link.readFile(100+piece,dest,4*piece);
        CHECK(same(dest,slice(raw.content,100+piece,piece)));
    }
    {
        struct FakeLog:Witness{
            void prepare(const Pages&,const Receipts&,const Releases&)override{}
            void confirm()override{}
        } log;
        Channel link(raw,3);
        Stage s(link,log);
        Bytes dest(piece);
        link.readFile(0,dest,8*piece);
        raw.failRead=true;
        for(int i=1;i<8;i++) {
            link.readFile(i*piece,dest,8*piece);
            CHECK(same(dest,slice(raw.content,i*piece,piece)));
        }
        CHECK(link.metrics().retries==1 && !link.failed());
        s.start();
        s.fresh(piece,Bytes(4*piece,48));
        s.cancel();
        CHECK(!raw.working && !s.changed());
        s.start();
        s.fresh(piece,Bytes(piece,17));
        s.write(2*piece+1,Bytes{19});
        s.accept();
        s.readFile(piece,dest,8*piece);
        CHECK(dest==Bytes(piece,17));
        s.readFile(2*piece,dest,8*piece);
        CHECK(dest[1]==19 && dest[0]==48);
        s.flush();
        link.writeNew(0,Bytes(piece,0x63));
        link.writeNew(piece/2,Bytes(piece,0xa4));
        link.sync();
        CHECK(link.get(0,piece/2)==Bytes(piece/2,0x63));
        CHECK(link.get(piece/2,piece)==Bytes(piece,0xa4));
        s.start();
        raw.failNextWrite=true;
        s.fresh(10*piece,Bytes(piece,99));
        s.cancel();
        CHECK(!raw.working && s.failed());
        REJECT(EIO,s.start());
    }
    {
        Channel link(raw,4);
        Bytes bytes(3*piece+4096);
        for(size_t i=0;i<bytes.size();++i)bytes[i]=uint8_t(i*13+i/piece);
        auto calls=raw.writes.load();
        for(size_t i=0;i<bytes.size();i+=32768)
            link.writeNew(i,slice(bytes,i,std::min<size_t>(32768,bytes.size()-i)));
        // The final partial batch is visible to a synchronous overlapping read.
        CHECK(link.get(3*piece,4096)==copyOf(View(bytes).last(4096)));
        link.sync();
        CHECK(raw.writes==calls+4 && link.metrics().writes==4);
        CHECK(link.metrics().streamed==bytes.size() && raw.ordered);
        Bytes reread(bytes.size());
        for(size_t i=0;i<reread.size();i+=16384)
            link.readFile(i,spanOut(reread,i,std::min<size_t>(16384,reread.size()-i)),bytes.size());
        CHECK(reread==bytes && link.metrics().hits>=3*piece-32768);
        link.writeNew(0,Bytes(4096,1));
        link.writeNew(2048,Bytes(8192,2));
        link.writeNew(2*piece,Bytes(4096,3));
        link.drain();
        CHECK(link.get(0,2048)==Bytes(2048,1));
        CHECK(link.get(2048,8192)==Bytes(8192,2));
        CHECK(link.get(2*piece,4096)==Bytes(4096,3));
        raw.failNextWrite=true;
        link.writeNew(5*piece,Bytes(4096,9));
        REJECT(EIO,link.sync());
        CHECK(link.failed());
    }
    REJECT(EINVAL,Channel bad(raw,0));
    std::cout<<"bounded file pipeline, ordered barriers, overlap, reorder, cancellation and failure OK\n";
}
