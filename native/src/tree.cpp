// SPDX-License-Identifier: MIT
#include "tree.hpp"
#include <numeric>

namespace db {
void resizeMapping(Pool& pool,const Geometry& g,Attribute& stream,U64 bytes,U64 initialized,bool forMft) {
    check(!stream.flags && !stream.lowest && initialized<=bytes,ENOTSUP,"unsupported stream mapping");
    U64 wanted=ceilDiv(bytes,g.cluster);
    U64 previous=stream.external?stream.allocated/g.cluster:0;
    auto runs=stream.runs;
    if(wanted>previous) {
        U64 next=runs.empty()?0:add(runs.back().lcn,runs.back().count);
        append(runs,pool.take(wanted-previous,previous,next,forMft));
    }else if(wanted<previous) {
        Runs give;
        while(!runs.empty() && runs.back().vcn>=wanted) {
            give.push_back(runs.back());
            runs.pop_back();
        }
        if(!runs.empty()){
            auto& last=runs.back();
            U64 keep=wanted-last.vcn;
            if(keep<last.count){
                give.push_back({wanted,last.lcn+keep,last.count-keep});
                last.count=keep;
            }
        }
        pool.give(give);
    }
    stream.setRuns(std::move(runs),bytes,initialized,g.cluster);
}

namespace {
using Keys=std::vector<const Entry*>;
using Children=std::vector<U64>;
U64 sizeOf(const Entry* item,bool branch) {return 16+(item?up(item->key.size(),8):0)+(branch?8:0);}

void node(Out dest,U64 start,const Keys& entries,const Children& children,bool objects) {
    bool branch=!children.empty();
    check(!branch || children.size()==entries.size()+1,EIO,"invalid child count");
    put32(dest,0,start);
    put32(dest,8,dest.size());
    put8(dest,12,branch?1:0);
    auto cursor=start;
    for(size_t i=0;i<=entries.size();++i) {
        const auto* entry=i<entries.size()?entries[i]:nullptr;
        auto n=sizeOf(entry,branch);
        auto bytes=spanOut(dest,cursor,n);
        put16(bytes,8,n);
        put16(bytes,12,(entry?0u:2u)+(branch?1u:0u));
        if(entry) {
            if(objects) {
                check(entry->key.size()==72 && read64(entry->key,16)==entry->ref,EIO,"invalid object mapping");
                put16(bytes,0,32);put16(bytes,2,56);put16(bytes,10,16);
            }else{
                put64(bytes,0,entry->ref);
                put16(bytes,10,entry->key.size());
            }
            copyIn(bytes,16,entry->key);
        }
        if(branch)put64(bytes,n-8,children[i]);
        cursor+=n;
    }
    put32(dest,4,cursor);
}

Bytes treeRoot(const Inspector& fs,const Keys& keys,const Children& branch,bool objects=false) {
    U64 n=32+sizeOf(nullptr,!branch.empty());
    for(auto e:keys)n+=sizeOf(e,!branch.empty());
    Bytes result(n);
    put32(result,0,objects?0:filename);put32(result,4,objects?0x13:1);
    put32(result,8,fs.g.index);
    put8(result,12,fs.g.index/fs.indexUnit());
    node(Out(result).subspan(16),16,keys,branch,objects);
    return result;
}

struct Builder {
    const Inspector& fs;
    bool objects;
    U64 usaCount;
    U64 head;
    std::vector<Bytes> pages;
    Builder(const Inspector& mounted,bool ids):fs(mounted),objects(ids),usaCount(fs.g.index/512+1),head(up(40+2*usaCount,8)){}
    U64 page(const Keys& index,const Children& down) {
        check(pages.size()<4096 && (pages.size()+1)*fs.g.index<=16*1024*1024,EFBIG,"directory edit too large");
        U64 id=pages.size()*(fs.g.index/fs.indexUnit());
        auto& b=pages.emplace_back(fs.g.index);
        copyText(b,0,"INDX");
        put16(b,4,40);put16(b,6,usaCount);
        put64(b,16,id);
        node(Out(b).subspan(24),head-24,index,down,objects);
        return id;
    }
    // Pack one level in collation order. Separator keys move to the
    // parent and are not duplicated in the leaves.
    U64 tree(Keys keys) {
        Children children;
        for(unsigned depth=0;depth<32;++depth){
            Keys upKeys;
            Children upper;
            auto branch=!children.empty();
            size_t first=0;
            do{
                auto end=first;
                U64 n=head+sizeOf(nullptr,branch);
                while(end<keys.size() && n+sizeOf(keys[end],branch)<=fs.g.index) {
                    n+=sizeOf(keys[end],branch); ++end;
                }
                if(end+1==keys.size() && end>first+1)--end;
                check(end>first,ENOSPC,"index entry exceeds node");
                Keys here(keys.data()+first,keys.data()+end);
                Children down;
                if(branch)down.assign(children.data()+first,children.data()+end+1);
                upper.push_back(page(here,down));
                if(end<keys.size())upKeys.push_back(keys[end]);
                first=end+1;
            }while(first<keys.size());
            if(upKeys.empty())return upper.front();
            check(upper.size()==upKeys.size()+1,EIO,"cannot balance index");
            keys=std::move(upKeys);children=std::move(upper);
        }
        fail(EFBIG,"index too deep");
    }
};
}
Bytes emptyTree(const Inspector& fs) {return treeRoot(fs,{},{});}
static void publishTree(const Inspector& fs,Stage& tx,Pool& pool,Record& folder,const std::vector<Entry>& entries,bool objects) {
    const auto name=objects?objectTree:directoryTree;
    check(folder.directory()!=objects && entries.size()<=131072,EFBIG,"directory capacity exceeded");
    auto& g=fs.g;
    Keys keys;
    keys.reserve(entries.size());
    U64 flat=48;
    for(auto& e:entries){keys.push_back(&e);flat+=sizeOf(&e,false);}
    if(!objects){
    std::sort(keys.begin(),keys.end(),[&](const Entry* l,const Entry* r){
        auto a=l->name(),b=r->name();
        auto order=fs.compare(a,b);
        return order ? order<0 : a<b;
    });
    for(size_t i=1;i<keys.size();++i)
        check(keys[i-1]->name()!=keys[i]->name(),EEXIST,"duplicate filename");
    }
    // Test the complete file record before collapsing to a resident index.
    if(flat<=g.record) {
        auto smaller=folder;
        if(smaller.find(indexStore,name))smaller.erase(indexStore,name);
        if(smaller.find(bitmap,name))smaller.erase(bitmap,name);
        smaller.need(indexRoot,name).setValue(treeRoot(fs,keys,{},objects));
        bool fits=true;
        try{(void)smaller.wire(g);}catch(const Fault& f){if(f.number!=ENOSPC)throw;fits=false;}
        if(fits) {
            for(unsigned type:{indexStore,bitmap})if(auto a=folder.find(type,name))pool.give(a->runs);
            folder=std::move(smaller);
            return;
        }
    }
    check(!entries.empty(),ENOSPC,"cannot publish empty directory");
    Builder builder(fs,objects);
    auto top=builder.tree(keys);
    folder.need(indexRoot,name).setValue(treeRoot(fs,{},Children{top},objects));
    if(!folder.find(indexStore,name))folder.insert(newResident(indexStore,name,{}));
    if(!folder.find(bitmap,name))folder.insert(newResident(bitmap,name,{}));
    auto& map=folder.need(bitmap,name);
    auto& stream=folder.need(indexStore,name);
    auto size=builder.pages.size()*g.index;
    auto old=stream.external?stream.valid:0;
    resizeMapping(pool,g,stream,size,size);
    Bytes alive(up(ceilDiv(builder.pages.size(),8),8));
    auto prior=Bytes(g.index);
    for(size_t i=0;i<builder.pages.size();++i) {
        auto& page=builder.pages[i];
        auto physical=i*g.index;
        setBit(alive,i,true);
        if(physical+g.index<=old) {
            fs.range(stream,physical,prior);
            if(has(prior,0,"INDX") && read16(prior,4)==40) {
                const auto token=read16(prior,40);
                // Encoding with the current update sequence checks the entire
                // prior wire image, including sector trailers and their saved
                // values. Leave a byte-identical INDX page and its sequence
                // alone. Newly allocated pages always take the write path.
                // Require an active slot in the old resident bitmap. For
                // other index layouts use the original full-write path.
                const bool wasLive=!map.external && i/8<map.value.size() && bit(map.value,i);
                if(wasLive && token && token!=65535){
                    put16(page,40,token-1u);
                    if(protect(page)==prior)continue;
                }
                put16(page,40,token);
            }
        }
        auto wire=protect(page);
        mappedWrite(tx,g,stream,physical,wire);
    }
    if(map.external || alive.size()>64) {
        resizeMapping(pool,g,map,alive.size(),alive.size());
        mappedWrite(tx,g,map,0,alive);
    }else map.setValue(std::move(alive));
}
void writeTree(const Inspector& fs,Stage& tx,Pool& pool,Record& folder,const std::vector<Entry>& entries) {
    publishTree(fs,tx,pool,folder,entries,false);
}
void writeObjectTree(const Inspector& fs,Stage& tx,Pool& pool,Record& store,const std::vector<Entry>& entries) {
    check(store.flags()&8u,EIO,"missing object index flag");
    publishTree(fs,tx,pool,store,entries,true);
}
Record releaseObjectId(const Inspector& fs,Stage& tx,Pool& pool,const Record& owner) {
    auto& id=owner.need(objectId);
    check(!id.external && !id.flags && id.name.empty() && (id.size()==16 || id.size()==64),
          ENOTSUP,"unsupported object identifier");
    auto parent=fs.slot(11);
    auto key=fs.lookup(parent,u"$ObjId");
    auto store=fs.open(key.ref);
    check(fs.belongs(store,parent.reference(),u"$ObjId") && (read32(store.need(si).value,32)&4u),
          EIO,"unexpected object id store");
    auto entries=fs.objectIndex(store);
    auto at=entries.end();
    for(auto it=entries.begin();it!=entries.end();++it){
        bool match=same(View(it->key).first(16),View(id.value).first(16));
        if(!match && it->ref!=owner.reference())continue;
        check(match && at==entries.end() && it->ref==owner.reference(),EIO,"inconsistent object id reference");
        at=it;
    }
    check(at!=entries.end(),EIO,"object identifier missing");
    entries.erase(at);
    writeObjectTree(fs,tx,pool,store,entries);
    return store;
}
} // namespace db
