// SPDX-License-Identifier: MIT
#include "stage.hpp"
#include <CommonCrypto/CommonDigest.h>
#include <dispatch/dispatch.h>
#include <atomic>

namespace db {
namespace {
constexpr U64 batchBytes=1024*1024;
// Bound the scatter list to 256 KiB of already staged journal pages.
constexpr size_t parallelLimit=64;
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
    dispatch_apply_f(4,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),&group,[](void* context,size_t lane) noexcept {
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
    dropSources();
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
    undo.clear();dropSources();editing=false;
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
    undo.clear();dropSources();editing=false;
}
void Stage::dropSources() noexcept {
    sourceAt.fill(hole);
    nextSource=0;
}
const Page* Stage::known(U64 base) const {
    if(editing && source)
        for(size_t i=0;i<slots;++i)if(sourceAt[i]==base){
            check(!failed(),EIO,"failed edit source");
            return &source[i];
        }
    return nullptr;
}
void Stage::readSource(U64 at,Out result) {
    const U64 offset=at%pageBytes,base=at-offset;
    const auto size=result.size();
    // Do not round an arbitrary file read, an unaligned probe or a
    // truncated last block out to a new physical sector.
    if(!editing || (size!=1024 && size!=2048 && size!=pageBytes) ||
       offset%size || !within(capacity(),base,pageBytes)){
        raw.read(at,result);
        return;
    }
    auto page=known(base);
    if(!page){
        if(!source)source=std::make_unique<Page[]>(slots);
        const auto i=nextSource;
        // A short or failed read may have modified this buffer.
        sourceAt[i]=hole;
        raw.read(base,source[i]);
        sourceAt[i]=base;
        nextSource=(i+1)%slots;
        page=&source[i];
    }
    copyIn(result,0,slice(*page,offset,size));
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
    if(auto prior=known(base))e.before=*prior;
    else raw.read(base,e.before);
    e.after=e.before;
    return saved.emplace(base,std::move(e)).first->second;
}
void Stage::write(U64 at,View bytes) {
    check(!broken,EIO,"write after failure");
    check(editing,EPERM,"mutation outside edit");
    check(within(capacity(),at,bytes.size()),EIO,"write out of bounds");
    while(!bytes.empty()) {
        // Share one physical read across consecutive untouched pages.
        // Keep a distinct undo record for every page, including a partial
        // first or last page whose neighbours must survive the overwrite.
        const auto inside=at%pageBytes;
        const auto origin=at-inside;
        if(bytes.size()>pageBytes-inside){
            auto limit=inside+std::min<U64>(bytes.size(),batchBytes-inside);
            auto next=saved.lower_bound(origin);
            if(next!=saved.end())limit=std::min(limit,next->first-origin);
            // A cached page is already the exact before-image for this
            // edit. Let touch() consume it once we reach its boundary.
            if(source)for(auto pos:sourceAt)if(pos>=origin)limit=std::min(limit,pos-origin);
            const auto pages=ceilDiv(limit,pageBytes);
            if(pages>=2 && within(capacity(),origin,pages*pageBytes)){
                check(saved.size()+pages<=maxPages,EFBIG,"edit exceeds staging capacity");
                U64 length=pages*pageBytes;
                Bytes prior(length);
                raw.read(origin,prior);
                for(U64 pos=0;pos<length;pos+=pageBytes){
                    auto base=origin+pos;
                    undo.try_emplace(base,std::nullopt);
                    auto current=saved.try_emplace(next,base);
                    copyIn(current->second.before,0,slice(prior,pos,pageBytes));
                    const auto skip=pos?0:inside;
                    const auto n=std::min<U64>(pageBytes,limit-pos)-skip;
                    if(n<pageBytes)current->second.after=current->second.before;
                    copyIn(current->second.after,skip,slice(bytes,pos+skip-inside,n));
                }
                const auto consumed=limit-inside;
                at+=consumed;bytes=bytes.subspan(consumed);
                continue;
            }
        }
        auto n=std::min(pageBytes-inside,U64(bytes.size()));
        copyIn(touch(origin).after,inside,bytes.first(n));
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
    // Speculative writes target whole pages outside the saved map.
    // The next user of such a page must wait for the channel, even when
    // this edit inspected it before reserving it.
    for(auto& base:sourceAt)if(at<=base && base<end)base=hole;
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
        if(it==saved.end() || it->first>=at+result.size()){readSource(at,result);break;}
        if(at<it->first) {
            auto n=it->first-at;
            readSource(at,result.first(n));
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
        // The rollback intent may overlap the first barrier. Never write
        // visible pages until the data and the intent are both durable.
        check(!saved.empty(),EIO,"unpublished allocation");
        log.protect(raw,saved,payload,freed);
        // The journal records each 4 KiB page individually, even when the
        // device can publish disjoint ranges in parallel. A single run uses
        // the sequential packer, avoiding a worker handoff.
        Bytes packed;
        auto it=saved.begin();
        if(saved.size()>1 && saved.size()<=parallelLimit && raw.parallelPublication() &&
           saved.rbegin()->first-it->first>(saved.size()-1)*pageBytes){
            std::array<Media::ProtectedPage,parallelLimit> pages{};
            size_t n=0;
            for(;it!=saved.end();++it)pages[n++]={it->first,it->second.after};
            raw.writeProtected(std::span(pages).first(n));
        }
        while(it!=saved.end()){
            const U64 first=it->first;
            U64 length=pageBytes;
            auto end=std::next(it);
            while(end!=saved.end() && length<batchBytes && end->first==first+length){
                ++end;length+=pageBytes;
            }
            if(length==pageBytes){
                raw.write(it->first,it->second.after);
                ++it;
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
