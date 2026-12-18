// SPDX-License-Identifier: MIT
#include "stage.hpp"
#include <CommonCrypto/CommonDigest.h>
#include <dispatch/dispatch.h>
#include <atomic>

namespace db {
namespace {
constexpr U64 batchBytes=1024*1024;
constexpr U64 minBatchPages=8;
constexpr U64 maxPages=16384;
}
Digest digest(View input) {
    Digest out{};
    check(input.size()<=UINT32_MAX,EOVERFLOW,"SHA-256 input too long");
    check(CC_SHA256(input.data(),CC_LONG(input.size()),out.data())==out.data(),EIO,"SHA-256 unavailable");
    return out;
}
void digestPages(View data,std::span<Digest> output) {
    const size_t pages=output.size();
    check(!(data.size()%pageBytes) && pages==data.size()/pageBytes,EINVAL,"invalid digest span");
    if(pages<64){
        for(size_t i=0;i<pages;++i)output[i]=digest(data.subspan(i*pageBytes,pageBytes));
        return;
    }
    // Disjoint output ranges retain the existing page order. dispatch_apply
    // joins all workers before either buffer is released or a write is sent.
    struct Group {
        const uint8_t* source;
        Digest* result;
        size_t pages;
        std::atomic<bool> failed{false};
    } group{data.data(),output.data(),pages};
    dispatch_apply_f(4,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),&group,[](void* context,size_t lane) noexcept {
        auto& job=*static_cast<Group*>(context);
        auto limit=job.pages*(lane+1)/4;
        for(auto i=job.pages*lane/4;i<limit;++i){
            auto* out=job.result[i].data();
            if(CC_SHA256(job.source+i*pageBytes,CC_LONG(pageBytes),out)!=out){
                job.failed.store(true,std::memory_order_relaxed);
                return;
            }
        }
    });
    check(!group.failed.load(std::memory_order_relaxed),EIO,"SHA-256 unavailable");
}
void Stage::start() {
    check(!failed(),EIO,"transaction failed");
    check(!editing,EBUSY,"nested edit");
    mark=payload.size();freeMark=freed.size();
    editing=true;
}
void Stage::cancel() noexcept {
    if(!editing)return;
    for(auto& [offset,bytes]:undo) {
        auto it=saved.find(offset);
        if(it==saved.end())continue;
        if(bytes)it->second.after=*bytes;
        else saved.erase(it);
    }
    freed.resize(freeMark);
    if(payload.size()>mark){
        // A failed operation can release its speculative allocation. Finish
        // all I/O to that address before a later operation can reuse it.
        try{raw.drain();}catch(...){broken=true;}
    }
    while(payload.size()>mark) {
        auto& record=payload.back();
        reserved.erase(record.base);
        submitted-=record.hashes.size()*pageBytes;
        payload.pop_back();
    }
    undo.clear();editing=false;
}
void Stage::accept() {
    check(editing && !broken,EIO,"no valid edit");
    // Adjacent receipts on successful operations can share one range.
    // Keep each 4 KiB SHA unchanged. Merge only at the commit point so a
    // cancelled edit never has to split a previously accepted receipt.
    if(mark && payload.size()==mark+1){
        auto& prev=payload[mark-1];
        auto& next=payload[mark];
        if(prev.end()==next.base && prev.hashes.size()+next.hashes.size()<=4096){
            auto a=reserved.find(prev.base),b=reserved.find(next.base);
            check(a!=reserved.end() && b!=reserved.end() && a->second==next.base && b->second==next.end(),
                  EIO,"lost reserved range");
            prev.hashes.insert(prev.hashes.end(),next.hashes.begin(),next.hashes.end());
            a->second=b->second;
            reserved.erase(b);
            payload.pop_back();
        }
    }
    // Released clusters stay quarantined in Pool until both barriers.
    // Merge only after success, so cancellation cannot shrink an older run.
    if(freeMark && freed.size()==freeMark+1){
        auto& prev=freed[freeMark-1];
        auto& next=freed[freeMark];
        if(prev.base+prev.length==next.base){
            prev.length+=next.length;
            freed.pop_back();
        }
    }
    undo.clear();editing=false;
}
Edit& Stage::touch(U64 base) {
    auto it=saved.find(base);
    if(it!=saved.end()) {
        if(!undo.contains(base))undo.emplace(base,it->second.after);
        return it->second;
    }
    check(saved.size()<maxPages && within(capacity(),base,pageBytes),EFBIG,"edit exceeds staging capacity");
    undo.try_emplace(base,std::nullopt);
    Edit e;
    raw.read(base,e.before);
    e.after=e.before;
    return saved.emplace(base,std::move(e)).first->second;
}
void Stage::write(U64 at,View bytes) {
    check(!broken,EIO,"write after failure");
    check(editing,EPERM,"mutation outside edit");
    check(within(capacity(),at,bytes.size()),EIO,"write out of bounds");
    while(!bytes.empty()) {
        // Only whole, previously untouched pages qualify for one shared
        // read. Undo and durable before/after records remain per page.
        if(at%pageBytes==0 && bytes.size()>=minBatchPages*pageBytes){
            auto limit=std::min<U64>(bytes.size(),batchBytes);
            auto next=saved.lower_bound(at);
            if(next!=saved.end())limit=std::min(limit,next->first-at);
            auto pages=limit/pageBytes;
            if(pages>=minBatchPages){
                check(saved.size()+pages<=maxPages,EFBIG,"edit exceeds staging capacity");
                U64 length=pages*pageBytes;
                Bytes prior(length);
                raw.read(at,prior);
                for(U64 pos=0;pos<length;pos+=pageBytes){
                    auto base=at+pos;
                    undo.try_emplace(base,std::nullopt);
                    auto current=saved.try_emplace(next,base);
                    copyIn(current->second.before,0,slice(prior,pos,pageBytes));
                    copyIn(current->second.after,0,slice(bytes,pos,pageBytes));
                }
                at+=length;bytes=bytes.subspan(length);
                continue;
            }
        }
        auto inside=at%pageBytes;
        auto n=std::min(pageBytes-inside,U64(bytes.size()));
        copyIn(touch(at-inside).after,inside,bytes.first(n));
        at+=n;bytes=bytes.subspan(n);
    }
}
void Stage::relinquish(U64 at,U64 length) {
    check(editing && !(at%pageBytes) && !(length%pageBytes) && within(capacity(),at,length),
          EIO,"invalid relinquished interval");
    freed.push_back({at,length});
}
void Stage::fresh(U64 at,View data) {
    check(!broken,EIO,"stream after failure");
    check(editing,EPERM,"stream outside edit");
    check(at%pageBytes==0 && data.size()%pageBytes==0 && !data.empty(),EINVAL,"unaligned new range");
    check(within(capacity(),at,data.size()),EIO,"stream out of bounds");
    auto end=at+data.size();
    auto page=saved.lower_bound(at);
    auto after=reserved.lower_bound(at);
    check((page==saved.end() || page->first>=end) &&
          (after==reserved.end() || after->first>=end) &&
          (after==reserved.begin() || std::prev(after)->second<=at),EIO,"range already referenced");
    check(data.size()<=16*1024*1024 && submitted+data.size()<=320*1024*1024 && payload.size()<16384,
          EFBIG,"payload capacity reached");
    Receipt r{at,{}};
    r.hashes.resize(data.size()/pageBytes);
    digestPages(data,r.hashes);
    payload.push_back(std::move(r));
    submitted+=data.size();
    reserved.emplace(at,end);
    try {raw.writeNew(at,data);}catch(...){broken=true;throw;}
}
void Stage::readFile(U64 at,Out result,U64 end,bool leading) {
    check(!failed() && end<=capacity() && within(end,at,result.size()),EIO,"invalid stream range");
    auto it=saved.lower_bound(at-at%pageBytes);
    if(it!=saved.end()){
        if(it->first<at+result.size()) {read(at,result);return;}
        end=std::min(end,it->first);
    }
    raw.readFile(at,result,end,leading);
}
void Stage::read(U64 at,Out result) {
    check(!broken && within(capacity(),at,result.size()),EIO,"unavailable read");
    auto it=saved.lower_bound(at-at%pageBytes);
    while(!result.empty()) {
        if(it==saved.end() || it->first>=at+result.size()){raw.read(at,result);break;}
        if(at<it->first) {
            auto n=it->first-at;
            raw.read(at,result.first(n));
            result=result.subspan(n);at+=n;
        }
        auto inside=at-it->first;
        auto n=std::min(U64(result.size()),pageBytes-inside);
        copyIn(result,0,slice(it->second.after,inside,n));
        result=result.subspan(n);at+=n;
        ++it;
    }
}
void Stage::flush() {
    check(ready(),EIO,"cannot flush interrupted edit");
    if(!changed())return;
    try {
        // A private draft may overlap the first barrier. Never write
        // visible pages until the data and the intent are both durable.
        check(!saved.empty(),EIO,"unpublished allocation");
        log.protect(raw,saved,payload,freed);
        // Keep page order, record boundaries and both durability barriers.
        // Batch consecutive after-images only after the journal is durable.
        Bytes packed;
        auto it=saved.begin();
        while(it!=saved.end()){
            const U64 first=it->first;
            U64 length=pageBytes;
            auto end=std::next(it);
            while(end!=saved.end() && length<batchBytes && end->first==first+length){
                ++end;length+=pageBytes;
            }
            if(length<minBatchPages*pageBytes){
                for(;it!=end;++it)raw.write(it->first,it->second.after);
            } else {
                packed.resize(length);
                for(;it!=end;++it)copyIn(packed,it->first-first,it->second.after);
                raw.write(first,packed);
            }
        }
        raw.sync();
        log.confirm();
        saved.clear();payload.clear();freed.clear();reserved.clear();submitted=0;
    } catch(...) { broken=true;throw; }
}
} // namespace db
