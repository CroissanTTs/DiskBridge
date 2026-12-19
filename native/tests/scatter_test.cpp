// SPDX-License-Identifier: MIT
// Exercise the same publication boundaries for new data and pure in-place
// edits. No test assumes order among disjoint requests.
#include "channel.hpp"
#include "stage.hpp"
#include "check.hpp"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <map>
using namespace db;
namespace {
constexpr U64 MiB=1ull<<20;
struct Device final:Media {
    Bytes image=Bytes(8*MiB,0x81);
    std::atomic<unsigned> barriers{},active{};
    std::atomic<bool> prepared{},parallel{};
    U64 fault=hole;
    std::mutex lock;
    std::condition_variable wake;
    std::map<U64,U64> runs;
    U64 capacity()const override{return image.size();}
    void read(U64 pos,Out out)override{copyIn(out,0,slice(image,pos,out.size()));}
    void write(U64 pos,View in)override{
        CHECK(in.size() && in.size()<=MiB && (prepared?barriers==1:barriers==0));
        {
            std::unique_lock held(lock);
            CHECK(runs.emplace(pos,in.size()).second);
            if(++active>1)parallel=true;
            wake.notify_all();
            if(prepared && !parallel)
                wake.wait_for(held,std::chrono::milliseconds(60),[&]{return parallel.load();});
        }
        const bool damage=pos<=fault && fault-pos<in.size();
        copyIn(image,pos,damage?in.first(fault-pos+512):in);
        --active;
        if(damage)fail(EIO,"torn grouped write");
    }
    void sync()override{
        CHECK(!active && barriers<2);
        if(prepared)CHECK(barriers==1);
        ++barriers;
    }
};
struct Journal final:Witness {
    Device& dev;
    bool done=false;
    explicit Journal(Device& d):dev(d){}
    void prepare(const Pages& pages,const Receipts& fresh,const Releases&)override{
        CHECK(!dev.active && dev.barriers==1 && fresh.empty() && pages.size()==36);
        for(auto& [at,page]:pages)CHECK(same(slice(dev.image,at,pageBytes),page.before));
        dev.prepared=true;
    }
    void confirm()override{CHECK(!dev.active && dev.barriers==2);done=true;}
};
void scattered(bool broken){
    Device disk;
    Journal log(disk);
    Channel channel(disk,3,true);
    Stage edit(channel,log);
    edit.start();
    for(unsigned i=0;i<12;++i)edit.write(i*5*pageBytes,Bytes(3*pageBytes,uint8_t(i+1)));
    edit.accept();
    if(broken){
        disk.fault=31*pageBytes;
        REJECT(EIO,edit.flush());
        CHECK(channel.failed() && edit.failed() && !log.done && disk.barriers==1);
        CHECK(disk.image[disk.fault+511]==7 && disk.image[disk.fault+512]==0x81);
        REJECT(EIO,channel.sync());
    }else{
        edit.flush();
        CHECK(log.done && disk.parallel && disk.runs.size()==12 && disk.barriers==2);
        CHECK(channel.metrics().stored==36*pageBytes && channel.metrics().writes==12);
        for(unsigned i=0;i<12;++i){
            CHECK(disk.runs.at(i*5*pageBytes)==3*pageBytes);
            CHECK(same(slice(disk.image,i*5*pageBytes,3*pageBytes),Bytes(3*pageBytes,uint8_t(i+1))));
            CHECK(same(slice(disk.image,(i*5+3)*pageBytes,2*pageBytes),Bytes(2*pageBytes,0x81)));
        }
    }
    CHECK(!disk.active);
}
void spanLimit(){
    Device disk;
    Channel channel(disk,3,true);
    std::vector<Media::ProtectedPage> pages;
    Bytes expected(MiB+2*pageBytes);
    for(size_t i=0;i<expected.size();i+=pageBytes){
        std::fill_n(expected.begin()+i,pageBytes,uint8_t(i/pageBytes));
        pages.push_back({i,slice(expected,i,pageBytes)});
    }
    auto last=pages.back();
    pages.back().base=0;
    REJECT(EINVAL,channel.writeProtected(pages));
    CHECK(!channel.failed() && disk.runs.empty());
    pages.back()=last;
    channel.sync();
    disk.prepared=true;
    channel.writeProtected(pages);
    channel.sync();
    CHECK(disk.runs.size()==2 && disk.runs.at(0)==MiB && disk.runs.at(MiB)==2*pageBytes);
    CHECK(same(slice(disk.image,0,expected.size()),expected));
}
}
int main(){
    scattered(false);
    scattered(true);
    spanLimit();
    std::cout<<"PASS protected range coalescing, ring rollover, torn interior sector and both barriers\n";
}
