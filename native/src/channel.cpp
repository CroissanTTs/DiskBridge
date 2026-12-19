// SPDX-License-Identifier: MIT
#include "channel.hpp"
#include "stage.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace db {
namespace {
constexpr size_t block=1024*1024;
using Clock=std::chrono::steady_clock;
struct Segment {
    std::uint8_t* data=nullptr;
    U64 base=0;
    size_t size=0,consumed=0;
    bool writing=false;
    std::atomic<bool> done{true};
    bool error=false;

    Segment()=default;
    Segment(const Segment&)=delete;
    Segment& operator=(const Segment&)=delete;
    ~Segment(){std::free(data);}
    void reset(U64 at,size_t length,bool write) {
        if(!data){
            void* buffer=nullptr;
            if(posix_memalign(&buffer,65536,block))fail(ENOMEM,"device queue allocation");
            data=static_cast<std::uint8_t*>(buffer);
        }
        base=at;size=length;consumed=0;writing=write;error=false;
    }
    Out span(){return {data,size};}
    U64 end() const {return base+size;}
    bool overlaps(U64 at,U64 length)const{return end()>at && base<at+length;}
};
}

// The owner serializes all filesystem state. Workers only see an immutable
// request and its dedicated slab. The owner must wait before recycling it.
// At most one direction owns the ring at a time, so a stale prefetched byte
// can never win a race with a later update.
struct Channel::Core {
    Media& raw;
    const size_t limit;
#ifdef DISKBRIDGE_QUEUE_TRIAL
    size_t writeSize=block;
    bool alignStreams=false;
#else
    static constexpr size_t writeSize=block;
#endif
    std::unique_ptr<Segment[]> ring;
    size_t head=0,count=0;
    // The owner alone can append to the next unsent slab. A read that
    // intersects it or a barrier publishes it before observing the device.
    bool pending=false;
    std::vector<std::thread> threads;
    std::mutex lock;
    std::condition_variable wake;
    size_t front=0,queued=0;
    bool stop=false;
    std::atomic<bool> poison{false};
    U64 expected=hole,readLimit=0;
    Counters stats;
    explicit Core(Media& m,unsigned p):raw(m),limit(2*std::clamp(p,1u,12u)),ring(new Segment[limit]){
        check(p>=1 && p<=12,EINVAL,"invalid device concurrency");
        threads.reserve(p);
        try{
            for(unsigned i=0;i<p;++i)threads.emplace_back([this]{run();});
        }catch(...){shutdown();throw;}
    }
    void shutdown()noexcept{
        {std::lock_guard held(lock);stop=true;}
        wake.notify_all();
        for(auto& thread:threads)thread.join();
    }
    ~Core(){finish();shutdown();}
    void run()noexcept {
        for(;;) {
            std::unique_lock held(lock);
            wake.wait(held,[&]{return queued||stop;});
            if(!queued)return;
            auto& work=ring[front];
            front=(front+1)%limit;
            --queued;held.unlock();
            try{
                if(work.writing)raw.write(work.base,work.span());
                else raw.read(work.base,work.span());
            } catch(...) {
                work.error=true;
                if(work.writing)poison=true;
            }
            work.done.store(true,std::memory_order_release);
            work.done.notify_one();
        }
    }
    void healthy()const{check(!poison && !raw.failed(),EIO,"device has a failed write");}
    Segment& slot(size_t i){return ring[(head+i)%limit];}
    void submit(){
        auto& work=slot(count);
        work.done.store(false,std::memory_order_relaxed);
        ++count;
        {std::lock_guard held(lock);++queued;}
        wake.notify_one();
    }
    void wait(Segment& work)noexcept{
        if(work.done.load(std::memory_order_acquire))return;
        auto t=Clock::now();
        work.done.wait(false,std::memory_order_acquire);
        stats.waitNanos+=U64(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t).count());
    }
    void retire()noexcept{
        wait(slot(0));
        head=(head+1)%limit;--count;
    }
    void publish(){
        if(!pending)return;
        submit();
        pending=false;
        ++stats.writes;
    }
    void finish()noexcept{
        publish();
        while(count)retire();
        expected=hole;readLimit=0;
    }
    bool writing(){return pending || (count && slot(0).writing);}
    void exclude(U64 pos,U64 length) {
        if(pending && slot(count).overlaps(pos,length))publish();
        if(writing())for(size_t i=0;i<count;++i)if(slot(i).overlaps(pos,length))wait(slot(i));
        healthy();
    }
    void direct(U64 pos,Out result){
        exclude(pos,result.size());
        raw.read(pos,result);stats.directBytes+=result.size();
    }
    void stream(U64 pos,View data) {
        if(!writing())finish();
        while(!data.empty()){
            if(pending && slot(count).end()!=pos)publish();
            if(count==limit)retire();
            auto& work=slot(count);
            if(!pending)work.reset(pos,0,true);
            size_t target=writeSize;
#ifdef DISKBRIDGE_QUEUE_TRIAL
            // A short prefix puts every following full request on its
            // natural boundary. Never add padding or split a small edit.
            if(alignStreams && !pending && data.size()>=writeSize)
                target-=size_t(pos%writeSize);
#endif
            auto n=std::min(target-work.size,data.size());
            exclude(pos,n);
            copyIn(Out(work.data,block),work.size,data.first(n));
            work.size+=n;
            pending=true;
            stats.streamed+=n;
            if(work.size==target)publish();
            data=data.subspan(n);pos+=n;
        }
    }
    void extend(U64 from,U64 end,bool small) {
        const auto window=small?std::min<size_t>(limit,4):limit;
        while(count<window && from<end){
            auto n=std::min<U64>(small?block/4:block,end-from);
            auto& work=slot(count);
            work.reset(from,n,false);
            submit();stats.speculative+=n;
            from+=n;
        }
    }
    void fetch(U64 at,Out result,U64 end,bool leading) {
        healthy();
        if(result.empty())return;
        auto next=at+result.size();
        bool sequential=expected==at && readLimit==end;
        if(writing() || readLimit!=end)finish();
        if(count && (at<slot(0).base || at>=slot(count-1).end()))finish();
        bool small=result.size()<65536;
        if(!count && !sequential) {
            // The first full-size request can prime a few whole blocks.
            // Stay inside the initialized run. Smaller probes keep the
            // single-block limit and seeks never start speculative I/O.
            if(leading && result.size()>=block/4 && end-next>=block){
                auto blocks=std::min<U64>(result.size()>=block?3:1,(end-next)/block);
                extend(next,next+blocks*block,false);
            }
            stats.misses+=result.size();
            direct(at,result);
            expected=next;readLimit=end;
            return;
        }
        readLimit=end;
        expected=next;
        if(!count)extend(at,end,small);
        while(!result.empty()) {
            Segment* hit=nullptr;
            for(size_t i=0;i<count;++i){
                auto& part=slot(i);
                if(part.base<=at && at<part.end()){hit=&part;break;}
            }
            if(!hit){
                finish();
                stats.misses+=result.size();
                direct(at,result);
                expected=next;readLimit=end;
                return;
            }
            auto inside=at-hit->base;
            size_t n=std::min<U64>(hit->size-inside,result.size());
            wait(*hit);
            if(hit->error){
                ++stats.retries;direct(at,result.first(n));
            }else{
                copyIn(result,0,hit->span().subspan(inside,n));
                stats.hits+=n;
            }
            if(inside<=hit->consumed)hit->consumed=std::max<size_t>(hit->consumed,inside+n);
            auto tail=slot(count-1).end();
            while(count && slot(0).consumed==slot(0).size)retire();
            extend(tail,end,small);
            result=result.subspan(n);at+=n;
        }
    }
};
Channel::Channel(Media& m,unsigned p,bool together):core(std::make_unique<Core>(m,p)),grouped(together){}
Channel::~Channel()=default;
#ifdef DISKBRIDGE_QUEUE_TRIAL
void Channel::trialQueue(unsigned workers,size_t bytes,bool aligned){
    core->healthy();
    check(workers>=1 && workers<=12 && (bytes==block || bytes==block/2 || bytes==block/4),
          EINVAL,"invalid trial queue");
    check(!core->pending && !core->count,EBUSY,"trial queue not idle");
    // Build the replacement off to the side. No outstanding work, no
    // volume state changes. Allocation failure leaves the old pool alive.
    auto next=std::make_unique<Core>(core->raw,workers);
    next->writeSize=bytes;
    next->alignStreams=aligned;
    next->stats=core->stats;
    core.swap(next);
}
#endif
U64 Channel::capacity()const{return core->raw.capacity();}
void Channel::read(U64 offset,Out result) {
    check(within(capacity(),offset,result.size()),EIO,"read outside device");
    core->direct(offset,result);
}
void Channel::readFile(U64 offset,Out result,U64 end,bool leading){
    check(end<=capacity() && within(end,offset,result.size()),EIO,"read outside file extent");
    core->fetch(offset,result,end,leading);
}
void Channel::writeNew(U64 offset,View source) {
    check(within(capacity(),offset,source.size()),EIO,"stream outside device");
    core->stream(offset,source);
}
void Channel::write(U64 offset,View source) {
    check(within(capacity(),offset,source.size()),EIO,"write outside device");
    drain();
    try {core->raw.write(offset,source);}
    catch(...){core->poison=true;throw;}
    core->stats.stored+=source.size();++core->stats.writes;
}
void Channel::writeProtected(std::span<const ProtectedPage> pages) {
    if(!grouped)return Media::writeProtected(pages);
    U64 end=0;
    // Validate the entire set before any new I/O. Never let independent
    // workers issue two overlapping writes, including at the ring wrap.
    for(const auto& page:pages){
        check(page.base>=end && !(page.base%pageBytes) && page.data.size()==pageBytes &&
              within(capacity(),page.base,pageBytes),EINVAL,"invalid protected page");
        end=page.base+pageBytes;
    }
    drain();
    try{
        auto& c=*core;
        while(!pages.empty()){
            // Pack directly into a queue slab. Page views point into the
            // owner's transaction and must not outlive this call.
            const auto base=pages.front().base;
            size_t n=1;
            while(n<pages.size() && n<block/pageBytes &&
                  pages[n].base==base+n*pageBytes)++n;
            if(c.count==c.limit)c.retire();
            c.healthy();
            auto& work=c.slot(c.count);
            work.reset(base,n*pageBytes,true);
            for(size_t i=0;i<n;++i)copyIn(work.span(),i*pageBytes,pages[i].data);
            pages=pages.subspan(n);
            c.submit();
            c.stats.stored+=work.size;
            ++c.stats.writes;
        }
        drain();
    }catch(...){
        core->finish();
        core->poison=true;
        throw;
    }
}
void Channel::drain(){
    core->finish();core->healthy();
}
void Channel::sync(){
    drain();
    try{core->raw.sync();}
    catch(...){core->poison=true;throw;}
    ++core->stats.barriers;
}
bool Channel::failed()const{return core->poison || core->raw.failed();}
Counters Channel::metrics()const{return core->stats;}
} // namespace db
