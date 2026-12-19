// SPDX-License-Identifier: MIT
#include "pool.hpp"

namespace db {
// The only supported Windows restart layout is LFS 1.1, 4 KiB restart
// pages, a single NTFS client and an explicit clean shutdown in both copies.
// Ambiguous histories require Windows. DiskBridge never erases or replays LFS.
static U64 restart(View raw,U64 logSize) {
    auto header=restore(raw,"RSTR");
    constexpr auto why="incompatible restart page";
    U64 at=read16(header,24);
    check(!read64(header,8) && read32(header,16)==4096 && read32(header,20)==4096 &&
          read16(header,26)==1 && read16(header,28)==1 && read16(header,4)>=30 &&
          read16(header,4)+2u*read16(header,6)<=at && !(at%8) && at<=448,EROFS,why);
    View data=View(header).subspan(at);
    U64 current=read64(data,0),size=read16(data,20),clients=read16(data,22);
    check(current && read16(data,8)==1 && read16(data,10)==65535 && read16(data,12)==0 &&
          (read16(data,14)&~1u)==2 && read32(data,16)==67u-unsigned(std::bit_width(logSize)) &&
          clients>=48 && !(clients%8) && clients+160==size && size<=data.size() &&
          read64(data,24)==logSize && read16(data,36)==48 && read16(data,38)==64,
          EROFS,why);
    auto client=slice(data,clients,160);
    check(read64(client,0)<=current && read64(client,8)<=current && read16(client,16)==65535 &&
          read16(client,18)==65535 && read32(client,28)==8 && readName(client,32,4)==u"NTFS",
          EROFS,why);
    return current;
}
static bool cleanLog(const Inspector& fs) {
    auto r=fs.slot(2);
    auto& log=r.need(dataType);
    if(!log.external || log.flags || log.valid<8192 || log.logical!=log.valid || log.valid%4096)return false;
    Bytes data(8192);
    fs.range(log,0,data);
    if(std::all_of(data.begin(),data.end(),[](auto x){return x==255;}))return true;
    try {
        auto a=restart(View(data).first(4096),log.valid);
        auto b=restart(View(data).last(4096),log.valid);
        return a==b;
    }catch(const Fault&){return false;}
}

Preflight audit(const Inspector& fs,bool ownedDirty) {
    const auto& g=fs.g;
    check(fs.recognizedState() && (!fs.dirty() || ownedDirty) && fs.version==0x301,EROFS,"NTFS volume requires attention");
    check(g.cluster>=pageBytes && g.cluster<=65536 && g.cluster%pageBytes==0 && g.sector<=pageBytes &&
          g.record>=1024 && g.record<=4096 && g.index<=16384 && g.blocks<=536870912,
          ENOTSUP,"unsupported writable geometry");
    check(within(fs.media.capacity(),g.sectors*g.sector,512) &&
          fs.media.get(g.sectors*g.sector,512)==fs.media.get(0,512),EIO,"backup boot sector differs");
    check(!fs.mft.find(attrList),ENOTSUP,"multi-record MFT");
    auto m=fs.mft.need(dataType);
    auto mir=fs.slot(1).need(dataType);
    U64 limit=fs.mirrorCount()*g.record;
    check(mir.external && !mir.flags && mir.runs.size()==1 && mir.runs[0].lcn==g.mirror &&
          mir.size()==limit && mir.valid==limit,EIO,"invalid MFT mirror placement");
    Bytes first(limit);
    fs.range(m,0,first);
    check(first==fs.get(mir,limit),EIO,"MFT mirror mismatch");
    check(cleanLog(fs),EROFS,"unsupported or pending NTFS journal");
    auto root=fs.slot(5);
    check(!(read32(root.need(si).value,32)&0x4e00u) && !root.find(reparse),
          EROFS,"compressed or special root");
    // Also runs on the ledger's reconstructed view, before any rollback
    // writes. Case comparisons use this volume's own NTFS upcase table.
    for(const auto& e:fs.directory(root)) {
        const auto name=e.name();
        check(fs.compare(name,u"hiberfil.sys")!=0,EROFS,"possible Windows hibernation");
        for(auto marker:{u"bootmgr",u"pagefile.sys",u"swapfile.sys"})
            check(fs.compare(name,marker)!=0,EROFS,"system volume");
        if(fs.compare(name,u"Windows")==0){
            auto item=fs.open(e.ref);
            check(e.user() && fs.belongs(item,root.reference(),name),EIO,"unconfirmed system directory");
            if(item.directory())for(const auto& child:fs.directory(item))
                check(fs.compare(child.name(),u"System32")!=0,EROFS,"system volume");
        }
    }
    auto records=fs.get(fs.mft.need(bitmap),4*1024*1024);
    check(m.valid==m.logical && m.logical<=2ULL*1024*1024*1024 && records.size()*8>=m.valid/g.record,
          ENOTSUP,"unsupported MFT capacity");
    Preflight result;
    result.clusters=fs.slot(6).need(dataType);
    check(result.clusters.external && !result.clusters.flags &&
          result.clusters.size()>=ceilDiv(g.blocks,8) &&
          result.clusters.valid==result.clusters.size(),EIO,"invalid allocation bitmap");
    result.allocation=fs.get(result.clusters,64*1024*1024);
    check(bit(result.allocation,0),EIO,"unallocated boot");
    Bytes seen(result.allocation.size());
    for(U64 at=0;at<m.valid;) {
        Bytes batch(std::min<U64>(1024*1024,m.valid-at));
        fs.range(m,at,batch);
        for(U64 pos=0;pos<batch.size();pos+=g.record) {
            U64 number=(at+pos)/g.record;
            auto bytes=slice(batch,pos,g.record);
            if(!bit(records,number)) {
                check(!has(bytes,0,"FILE") || !(read16(bytes,22)&1),EIO,"live MFT slot marked unused");
                continue;
            }
            auto item=Record::parse(g,bytes,number);
            check(item.live(),EIO,"allocated MFT slot not live");
            ++result.live;
            check(!item.base() && !item.find(attrList),ENOTSUP,"extended record cannot be audited");
            for(auto& attr:item.attrs) if(attr.external) {
                U64 sum=0;
                for(auto r:attr.runs) {
                    sum=add(sum,r.count);
                    if(r.lcn==hole) {
                        check(number==8 || (attr.flags&0x8001u),EIO,"unexplained sparse clusters");
                        continue;
                    }
                    check(within(g.blocks,r.lcn,r.count),EIO,"allocation outside volume");
                    for(U64 c=r.lcn;c<r.lcn+r.count;++c){
                        check(bit(result.allocation,c) && !bit(seen,c),EIO,"free or cross-linked cluster");
                        setBit(seen,c,true);
                    }
                }
                check(!attr.lowest && sum==attr.allocated/g.cluster,EIO,"incomplete allocation");
            }
        }
        at+=batch.size();
    }
    for(unsigned number=0;number<=11;++number)
        check(bit(records,number),EIO,"missing system record");
    // The first allocation after a remount must not begin inside the old
    // file just because that is where a previous session started. During
    // the existing bitmap pass, remember a contiguous free data region.
    // Keep the usual lower eighth available for MFT expansion.
    U64 start=g.blocks/8,best=0;
    for(U64 i=0;i<g.blocks;++i) {
        if(bit(result.allocation,i)){
            start=std::max(start,i+1);continue;
        }
        ++result.free;
        if(i>=start && i-start>=best) {
            result.dataStart=start;
            best=i-start+1;
        }
    }
    return result;
}
void mappedWrite(Stage& tx,const Geometry& g,const Attribute& map,U64 offset,View data) {
    check(map.external && !map.flags && within(map.allocated,offset,data.size()),EIO,"mapped write bounds");
    while(!data.empty()){
        auto range=translate(g,map,offset);
        check(range.physical!=hole,EIO,"missing physical block");
        auto n=std::min(range.length,U64(data.size()));
        tx.write(range.physical,data.first(n));
        data=data.subspan(n);offset+=n;
    }
}
void append(Runs& dst,const Runs& from) {
    for(auto r:from) {
        if(!dst.empty()) {
            auto& prev=dst.back();
            check(r.vcn==add(prev.vcn,prev.count),EIO,"non-contiguous virtual extent");
            if(prev.lcn!=hole && add(prev.lcn,prev.count)==r.lcn) {
                prev.count=add(prev.count,r.count);
                continue;
            }
        }
        dst.push_back(r);
    }
}
Pool::Pool(Stage& s,const Inspector& fs,Preflight facts):tx(s),g(fs.g),
    attr(std::move(facts.clusters)),used(std::move(facts.allocation)),held(used.size()),
    cursor(facts.dataStart ? facts.dataStart : g.blocks/8),available(facts.free) {}

void Pool::begin() {
    check(!active,EBUSY,"allocator edit already running");
    oldCursor=cursor;
    mark=retired.size();
    active=true;
}
void Pool::cancel() noexcept {
    if(!active)return;
    for(auto it=steps.rbegin();it!=steps.rend();++it){
        invalidate(it->at,it->n);
        for(U64 i=it->at;i<it->at+it->n;++i) {
            setBit(used,i,!it->taking);
            if(!it->taking)setBit(held,i,false);
        }
        if(it->taking)available+=it->n;
        else available-=it->n;
    }
    cursor=oldCursor;
    retired.resize(mark);
    steps.clear();
    active=false;
}
void Pool::accept() {
    check(active,EIO,"unpaired allocator edit");
    steps.clear();active=false;
}
void Pool::releaseCommitted() {
    check(tx.ready() && !tx.changed() && !active,EIO,"early allocation reuse");
    for(auto r:retired){
        invalidate(r.lcn,r.count);
        for(U64 i=r.lcn;i<r.lcn+r.count;++i)setBit(held,i,false);
    }
    retired.clear();
}
void Pool::change(U64 at,U64 n,bool taking) {
    check(active && n && at && within(g.blocks,at,n),EIO,"invalid cluster range");
    for(U64 c=at;c<at+n;++c)
        check(bit(used,c)!=taking && !bit(held,c),EIO,"cluster ownership mismatch");
    if(!taking){
        retired.push_back({0,at,n});
        tx.relinquish(mul(at,g.cluster),mul(n,g.cluster));
    }
    steps.push_back({at,n,taking});
    invalidate(at,n);
    for(U64 c=at;c<at+n;++c) {
        setBit(used,c,taking);
        if(!taking)setBit(held,c,true);
    }
    if(taking)available-=n;
    else available+=n;
    auto start=at/8,end=ceilDiv(at+n,8);
    mappedWrite(tx,g,attr,start,slice(used,start,end-start));
}
// One summary per 8192 clusters, built lazily on a miss. The maximum
// supported volume needs at most 512 KiB. Cache only search hints. take()
// still checks both bitmaps before making any allocation.
void Pool::invalidate(U64 at,U64 n) noexcept {
    if(regions.empty())return;
    for(U64 i=at/regionSize;i<=(at+n-1)/regionSize;++i)
        regions[i].longest=UINT16_MAX;
}
std::optional<U64> Pool::distant(U64 n) const {
    if(regions.empty()){
        try {regions.resize(ceilDiv(g.blocks,regionSize));}
        catch(const std::bad_alloc&){return {};}
    }
    U64 carry=0,choice=0,best=0;
    auto consider=[&](U64 at,U64 length){
        if(length>best){best=length;choice=at;}
    };
    for(U64 i=0;i<regions.size();++i){
        const auto first=i*regionSize;
        const auto end=std::min(first+regionSize,g.blocks);
        auto& span=regions[i];
        if(span.longest==UINT16_MAX){
            U64 run=0;
            span.longest=span.offset=span.prefix=span.suffix=0;
            for(U64 at=first;at<end;){
                const unsigned mask=unsigned(used[at/8])|unsigned(held[at/8]);
                // Whole empty or occupied bytes dominate ordinary bitmaps.
                if(at && at%8==0 && end-at>=8 && (mask==0||mask==255)){
                    run=mask?0:run+8;at+=8;
                }else{
                    run=at && !(mask&(1u<<(at%8)))?run+1:0;
                    ++at;
                }
                if(run==at-first)span.prefix=std::uint16_t(run);
                if(run>span.longest){
                    span.longest=std::uint16_t(run);
                    span.offset=std::uint16_t(at-first-run);
                }
            }
            span.suffix=std::uint16_t(run);
        }
        consider(first-carry,carry+span.prefix);
        consider(first+span.offset,span.longest);
        carry=span.prefix==end-first?carry+span.prefix:span.suffix;
    }
    if(best<n)return {};
    return choice;
}
std::optional<U64> Pool::contiguous(U64 n,U64 following) const {
    check(active && n,EPERM,"allocation probe outside edit");
    if(n>available || available-n<ceilDiv(1024*1024,g.cluster))return {};
    const U64 budget=add(n,8192);
    const U64 first=cursor && cursor<g.blocks?cursor:1;
    // Prefer the current sequential allocation. If another stream has
    // moved that cursor into a large occupied extent, also probe after
    // this file. No search result authorizes reusing quarantined clusters.
    for(U64 start:{first,following,U64(1)}) {
        if(!start || start>=g.blocks)continue;
        U64 at=start;
        U64 end=std::min(g.blocks,add(at,budget));
        U64 length=0;
        while(at<end) {
            if(at%8==0 && (used[at/8]|held[at/8])==255) {
                length=0;at+=8;continue;
            }
            if(bit(used,at) || bit(held,at))length=0;
            else if(++length==n)return at+1-n;
            ++at;
        }
    }
    return distant(n);
}
Runs Pool::take(U64 n,U64 first,U64 preferred,bool forMft) {
    check(active,EPERM,"allocation outside edit");
    check(n<=available,ENOSPC,"volume full");
    Runs result;
    U64 start=preferred && preferred<g.blocks?preferred:(forMft?g.mft:cursor);
    if(!start || start>=g.blocks)start=1;
    auto valid=[&](U64 i){return !bit(used,i) && !bit(held,i);};
    for(unsigned pass=0;pass<2 && n;++pass) {
        U64 at=pass?1:start,end=pass?start:g.blocks;
        while(at<end && n) {
            if(at%8==0 && (used[at/8]|held[at/8])==255){at+=8;continue;}
            if(!valid(at)){++at;continue;}
            U64 from=at;
            while(at<end && at-from<n && valid(at))++at;
            auto count=at-from;
            check(result.size()<4096,ENOSPC,"too many fragments");
            change(from,count,true);
            result.push_back({first,from,count});
            n-=count;first+=count;
            if(!forMft)cursor=at;
        }
    }
    check(n==0,ENOSPC,"allocation deferred until checkpoint");
    return result;
}
void Pool::give(const Runs& ranges) {
    for(auto r:ranges)change(r.lcn,r.count,false);
}
} // namespace db
