// SPDX-License-Identifier: MIT
#include "inspect.hpp"
#include <set>
namespace db {
bool bit(View bytes,U64 i){return (read8(bytes,i/8) & (1u<<(i%8)))!=0;}
void setBit(Out bytes,U64 i,bool on){
    unsigned old=read8(bytes,i/8),mask=1u<<(i%8);
    put8(bytes,i/8,on?old|mask:old&~mask);
}
Piece translate(const Geometry& g,const Attribute& a,U64 off) {
    check(a.external && off<a.allocated,EIO,"unmapped stream offset");
    const U64 target=off/g.cluster;
    auto it=std::upper_bound(a.runs.begin(),a.runs.end(),target,[](U64 n,const Run& r){return n<r.vcn;});
    check(it!=a.runs.begin(),EIO,"missing first extent");
    --it;
    U64 inside=off-mul(it->vcn,g.cluster), length=mul(it->count,g.cluster);
    check(inside<length,EIO,"missing extent");
    U64 disk=it->lcn==hole?hole:add(mul(it->lcn,g.cluster),inside);
    return {disk,length-inside};
}

void Inspector::range(const Attribute& a,U64 offset,Out out,bool fileData) const {
    check(within(a.size(),offset,out.size()),EIO,"stream bounds");
    check(!(a.flags&0x40ffu),ENOTSUP,"compressed or encrypted stream");
    if(!a.external) {
        copyIn(out,0,slice(a.value,offset,out.size()));
        return;
    }
    while(!out.empty()) {
        if(offset>=a.valid){std::fill(out.begin(),out.end(),0); break;}
        auto piece=translate(g,a,offset);
        U64 n=std::min({piece.length,U64(out.size()),a.valid-offset});
        check(n>0,EIO,"empty mapping");
        if(piece.physical==hole) {
            check((a.flags&0x8000u)!=0,EIO,"unexpected sparse run");
            std::fill_n(out.data(),n,0);
        } else {
            check(within(media.capacity(),piece.physical,n),EIO,"bad physical range");
            if(fileData)media.readFile(piece.physical,out.first(n),
                                       add(piece.physical,std::min(piece.length,a.valid-offset)),offset==0);
            else media.read(piece.physical,out.first(n));
        }
        out=out.subspan(n);offset+=n;
    }
}
Bytes Inspector::get(const Attribute& a,U64 maximum) const {
    check(a.size()<=maximum,EFBIG,"attribute too large");
    Bytes bytes(a.size());
    range(a,0,bytes);
    return bytes;
}
Record Inspector::slot(U64 n) const {
    const auto& m=mft.need(dataType);
    check(within(m.valid,mul(n,g.record),g.record),ENOENT,"MFT entry outside initialized area");
    Bytes wire(g.record);
    range(m,n*g.record,wire);
    return Record::parse(g,wire,n);
}
Record Inspector::open(U64 ref) const {
    auto r=slot(refIndex(ref));
    check(r.live() && r.reference()==ref && !r.base(),ESTALE,"file reference no longer live");
    check(!r.find(attrList),ENOTSUP,"extension records require a complete attribute list");
    return r;
}
size_t Inspector::readFile(const Record& r,U64 offset,Out out) const {
    check(r.live() && !r.directory(),EISDIR,"regular file required");
    check(!r.find(reparse) && !r.find(attrList),ENOTSUP,"reparse point or extension record");
    const auto& stream=r.need(dataType);
    if(offset>=stream.size())return 0;
    size_t n=std::min(U64(out.size()),stream.size()-offset);
    range(stream,offset,out.first(n),true);
    return n;
}
Inspector::Inspector(Media& backing):media(backing) {
    g=Geometry::from(media.get(0,512),media.capacity());
    mft=Record::parse(g,media.get(mul(g.mft,g.cluster),g.record),0);
    const auto& file=mft.need(dataType);
    check(mft.live() && file.external && !file.flags && !file.runs.empty() &&
          file.runs[0].lcn==g.mft && file.valid>=11*g.record && !(file.valid%g.record),
          EIO,"invalid MFT mapping");
    auto volume=slot(3);
    const auto& info=volume.need(volumeInfo);
    check(!info.external && volume.live(),EIO,"volume information missing");
    version=(unsigned(read8(info.value,8))<<8)|read8(info.value,9);
    flags=read16(info.value,10);
    check(version==0x301,ENOTSUP,"NTFS 3.1 required");
    if(auto name=volume.find(volumeLabel)) {
        auto value=get(*name,512);
        check(value.size()%2==0,EIO,"invalid label");
        label=readName(value,0,value.size()/2);
    }
    auto tab=get(slot(10).need(dataType),131072);
    check(tab.size()==131072,EIO,"invalid uppercase table");
    upcase=readName(tab,0,65536);
    for(unsigned i=0;i<65536;++i)
        check(upcase[upcase[i]]==upcase[i],EIO,"inconsistent uppercase table");
    for(unsigned i=0;i<26;++i)check(upcase['a'+i]=='A'+i,EIO,"invalid case folding");
}
int Inspector::compare(std::u16string_view a,std::u16string_view b) const {
    for(size_t i=0;i<std::min(a.size(),b.size());++i) {
        auto x=upcase[a[i]],y=upcase[b[i]];
        if(x!=y) return x<y?-1:1;
    }
    if(a.size()==b.size())return 0;
    return a.size()<b.size()?-1:1;
}
bool Inspector::belongs(const Record& r,U64 parent,std::u16string_view name) const {
    for(auto& a:r.attrs) if(a.type==filename && !a.external && read64(a.value,0)==parent &&
        readName(a.value,66,read8(a.value,64))==name) return true;
    return false;
}
Entry Inspector::lookup(const Record& folder,std::u16string_view name) const {
    std::optional<Entry> match;
    for(auto& e:directory(folder)) {
        if(!e.user())continue;
        const auto candidate=e.name();
        if(candidate==name)return e;
        if(!compare(name,candidate)){
            check(!match,ENOTSUP,"ambiguous case variants");
            match=e;
        }
    }
    if(match)return *match;
    fail(ENOENT,"name absent");
}

namespace {
struct Visit {
    const Inspector& fs;
    const Attribute* allocation;
    Bytes active;
    std::set<U64> visited;
    std::vector<Entry> entries;
    U64 budget=96*1024*1024;
    bool objects=false;
    void visit(View node,unsigned level,U64 minBegin,U64 pageAt=hole) {
        check(level<=32 && node.size()>=16,EIO,"unbounded directory traversal");
        U64 begin=read32(node,0), used=read32(node,4), capacity=read32(node,8);
        check(begin>=minBegin && begin%8==0 && used<=capacity && capacity<=node.size() &&
              within(used,begin,16),EIO,"invalid directory node");
        auto kind=read8(node,12);
        check(kind<=1,EIO,"unsupported index kind");
        for(U64 pos=begin;within(used,pos,16);) {
            U64 len=read16(node,pos+8), keylen=read16(node,pos+10);
            unsigned flags=read16(node,pos+12);
            check(len>=16 && len%8==0 && within(used,pos,len) && flags<=3 &&
                  ((flags&1u)!=0)==(kind==1),EIO,"invalid index entry");
            auto e=slice(node,pos,len);
            if(flags&1u) {
                check(allocation && len>=24 && keylen<=len-24,EIO,"missing directory child");
                U64 vcn=read64(e,len-8), address=mul(vcn,fs.indexUnit());
                check(address%fs.g.index==0 && bit(active,address/fs.g.index) &&
                      visited.insert(vcn).second && visited.size()<=65536,EIO,"invalid directory child");
                Bytes wire(fs.g.index);
                fs.range(*allocation,address,wire);
                auto page=restore(wire,"INDX");
                U64 fix=read16(page,4);
                check(read64(page,16)==vcn && fix>=40,EIO,"index identity mismatch");
                visit(View(page).subspan(24),level+1,fix+U64(read16(page,6))*2-24,address);
            }
            if(flags&2u) {
                check(keylen==0 && pos+len==used,EIO,"invalid directory terminator");
                return;
            }
            if(objects) {
                check(keylen==16 && read16(e,0)==32 && read16(e,2)==56 && !read32(e,4) &&
                      len==88+8u*kind && budget>=72,EIO,"malformed object id entry");
                budget-=72;
                entries.push_back({read64(e,32),copyOf(slice(e,16,72))});
            }else{
                check(keylen>=68 && keylen<=len-16 && keylen<=budget,EIO,"invalid filename key");
                auto key=slice(e,16,keylen);
                check(keylen==66+2u*read8(key,64) && read8(key,65)<=3,EIO,"bad filename length");
                budget-=keylen;
                entries.push_back({read64(e,0),copyOf(key),pageAt,pos+(level?24u:16u)});
            }
            pos+=len;
        }
        fail(EIO,"missing directory terminator");
    }
};
}
std::vector<Entry> Inspector::directory(const Record& folder) const {
    check(folder.live() && folder.directory(),ENOTDIR,"not a directory");
    check(!folder.find(attrList) && !folder.find(reparse),ENOTSUP,"unsupported directory type");
    auto& root=folder.need(indexRoot,directoryTree);
    check(!root.external && read32(root.value,0)==filename && read32(root.value,4)==1 &&
          read32(root.value,8)==g.index,EIO,"unsupported filename index");
    Visit state{*this,folder.find(indexStore,directoryTree),{},{},{}};
    if(state.allocation) {
        check(state.allocation->external,EIO,"resident index allocation");
        state.active=get(folder.need(bitmap,directoryTree),1024*1024);
    }
    state.visit(slice(root.value,16,root.value.size()-16),0,16);
    U64 active=0;
    for(auto byte:state.active)active+=unsigned(std::popcount(byte));
    check(active==state.visited.size(),EIO,"unreachable directory pages");
    for(size_t i=1;i<state.entries.size();++i) {
        auto left=state.entries[i-1].name(),right=state.entries[i].name();
        auto order=compare(left,right);
        check(order<0 || (!order && left<right),EIO,"unsorted directory entries");
    }
    return std::move(state.entries);
}
std::vector<Entry> Inspector::objectIndex(const Record& store) const {
    check(store.live() && !store.directory() && (store.flags()&8u),EIO,"not an object id index");
    const auto& root=store.need(indexRoot,objectTree);
    check(!root.external && !root.flags && !read32(root.value,0) && read32(root.value,4)==0x13 &&
          read32(root.value,8)==g.index,EIO,"unexpected object id index");
    Visit state{*this,store.find(indexStore,objectTree),{},{},{}};
    state.objects=true;
    if(state.allocation) {
        check(state.allocation->external && !state.allocation->flags,EIO,"unsupported object id storage");
        state.active=get(store.need(bitmap,objectTree),1024*1024);
    }
    state.visit(slice(root.value,16,root.value.size()-16),0,16);
    U64 active=0;
    for(auto byte:state.active)active+=unsigned(std::popcount(byte));
    check(active==state.visited.size(),EIO,"unreachable object id pages");
    for(size_t i=1;i<state.entries.size();++i) {
        const auto& a=state.entries[i-1].key;const auto& b=state.entries[i].key;
        bool less=false;
        for(U64 at=0;at<16;at+=4) {
            auto x=read32(a,at),y=read32(b,at);
            if(x!=y){less=x<y;break;}
        }
        check(less,EIO,"unsorted object identifiers");
    }
    return std::move(state.entries);
}
} // namespace db
