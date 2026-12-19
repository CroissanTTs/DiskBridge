// SPDX-License-Identifier: MIT
#include "channel.hpp"
#include "check.hpp"
#include "trial_queue.hpp"
#include <atomic>
using namespace db;
using local_ntfs::TestQueue;
namespace {
constexpr U64 MiB=1ull<<20;
struct Sample:Media {
    Bytes contents=Bytes(12*MiB);
    std::atomic<unsigned> runs{},limit{},misaligned{};
    std::atomic<bool> bad{};
    U64 capacity()const override{return contents.size();}
    void read(U64 off,Out b)override{copyIn(b,0,slice(contents,off,b.size()));}
    void write(U64 off,View b)override{
        if(bad)fail(EIO,"failed");
        CHECK(b.size()<=limit);
        ++runs;
        if(b.size()==limit && off%limit)++misaligned;
        copyIn(contents,off,b);
    }
    void sync()override{}
};
void devices(){
    Sample sample;
    Channel pipe(sample,6,true);
    const Bytes first(4096,0x3E);
    sample.limit=MiB;
    pipe.writeNew(0,first);
    REJECT(EBUSY,pipe.trialQueue(2,MiB));
    pipe.sync();
    REJECT(EINVAL,pipe.trialQueue(0,MiB));
    REJECT(EINVAL,pipe.trialQueue(15,MiB));
    REJECT(EINVAL,pipe.trialQueue(2,1));
    REJECT(EINVAL,pipe.trialQueue(2,MiB*2));
    CHECK(sample.runs==1 && sample.contents[0]==0x3E);
    U64 sent=first.size(),barriers=1;
    for(auto profile:TestQueue::choices){
        sample.limit=profile.bytes;
        const auto count=sample.runs.load();
        pipe.trialQueue(profile.depth,profile.bytes,profile.aligned);
        Bytes data(7*MiB+3*4096,uint8_t(102+barriers));
        pipe.writeNew(MiB,data);
        sent+=data.size();
        pipe.sync();
        ++barriers;
        CHECK(pipe.metrics().barriers==barriers && pipe.metrics().streamed==sent);
        CHECK(sample.runs-count==ceilDiv(data.size(),profile.bytes));
        CHECK(same(slice(sample.contents,MiB,data.size()),data));
    }
    // A misaligned allocation must not shift every full transfer. No
    // padding writes before/after the allocation, even for a short tail.
    for(auto length:{MiB,MiB/2,MiB/4}){
        sample.limit=length;
        pipe.trialQueue(6,length,true);
        std::fill(sample.contents.begin(),sample.contents.end(),0x8D);
        sample.misaligned=0;
        const U64 start=3*4096;
        const Bytes span(6*MiB+7*4096,0xB5);
        for(size_t i=0;i<span.size();i+=MiB)
            pipe.writeNew(start+i,slice(span,i,std::min<U64>(span.size()-i,MiB)));
        pipe.sync();
        CHECK(!sample.misaligned && same(slice(sample.contents,start,span.size()),span));
        CHECK(sample.contents[start-1]==0x8D && sample.contents[start+span.size()]==0x8D);
    }
    sample.bad=true;
    pipe.writeNew(MiB,first);
    REJECT(EIO,pipe.sync());
    REJECT(EIO,pipe.trialQueue(6,MiB));
    CHECK(pipe.failed());
}
void study(){
    for(unsigned trial=0;trial<4;++trial){
        TestQueue sweep;
        CHECK(sweep.index()==0);
        for(unsigned i=0;i<500;++i){
            CHECK(!sweep.next(1,MiB,20'000'000));
            CHECK(!sweep.next(70,70*MiB,90'000'000));
        }
        CHECK(sweep.index()==0 && !sweep.done());
        unsigned changes=0;
        for(unsigned k=0;k<900 && !sweep.done();++k){
            const auto active=sweep.index();
            const auto target=TestQueue::choices.size()-2;
            U64 ns=100'000'000;
            if(trial==1 && active==target)ns=79'000'000;
            if(trial==2 && active==target)ns=99'000'000;
            if(trial==3 && active==target)ns=610'000'000;
            const auto change=sweep.next(72,72*MiB,ns);
            if(change)++changes;
            CHECK(change==(active!=sweep.index()));
        }
        CHECK(sweep.done() && changes>0);
        CHECK(sweep.index()==(trial==1?TestQueue::choices.size()-2:0));
        for(unsigned k=0;k<20;++k)CHECK(!sweep.next(72,72*MiB,81'000'000));
    }
    TestQueue stopped;
    for(unsigned k=0;k<500 && stopped.index()==0;++k)stopped.next(72,72*MiB,75'000'000);
    CHECK(stopped.index()!=0);
    stopped.stop(0);
    CHECK(stopped.index()==0 && stopped.done());
    CHECK(!stopped.next(72,72*MiB,132'000'000));
}
}
int main(){
    devices();study();
    std::cout<<"PASS idle-only tuning, exact metrics, unchanged failures, bounded choices, steady fallback and cutoff\n";
}
