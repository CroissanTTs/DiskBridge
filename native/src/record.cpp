// SPDX-License-Identifier: MIT
#include "record.hpp"
#include <set>
#include <utility>

namespace db {
namespace {
Attribute decodeAttribute(const Geometry& g,View wire) {
    Attribute a;
    a.type=read32(wire,0);
    a.original=copyOf(wire);
    a.flags=read16(wire,12);
    a.instance=read16(wire,14);
    const auto form=read8(wire,8);
    check(form<=1 && a.type!=0 && a.type!=UINT32_MAX,EIO,"attribute form");
    a.external=form==1;
    const U64 fixed=a.external?64:24;
    const U64 nameBytes=U64(read8(wire,9))*2;
    U64 end=fixed;
    if(nameBytes) {
        const U64 start=read16(wire,10);
        check(start>=fixed && !(start%2),EIO,"attribute name overlaps header");
        a.name=readName(wire,start,nameBytes/2);
        end=start+nameBytes;
    }
    if(!a.external) {
        U64 offset=read16(wire,20);
        check(offset>=end,EIO,"resident attribute overlap");
        a.residentFlags=read8(wire,22);
        a.value=copyOf(slice(wire,offset,read32(wire,16)));
    } else {
        a.lowest=read64(wire,16);
        U64 high=read64(wire,24);
        check(high==UINT64_MAX || high<=INT64_MAX,EIO,"invalid highest VCN");
        U64 pairs=read16(wire,32);
        check(pairs>=end && pairs<wire.size(),EIO,"mapping pair offset");
        a.allocated=read64(wire,40);
        a.logical=read64(wire,48);
        a.valid=read64(wire,56);
        if(!a.lowest) {
            check(a.valid<=a.logical && a.logical<=a.allocated && a.allocated<=INT64_MAX &&
                  a.allocated%g.cluster==0,EIO,"invalid stream sizes");
        }
        a.runs=unpackRuns(wire.subspan(pairs),a.lowest,high==UINT64_MAX?0:high+1,g.blocks);
        if(!a.lowest && !a.runs.empty()) {
            auto last=a.runs.back();
            check(last.vcn+last.count<=a.allocated/g.cluster,EIO,"mapped past allocation");
        }
    }
    return a;
}
}
Attribute newResident(unsigned type,std::u16string name,Bytes value) {
    Attribute a;
    a.name=std::move(name);
    a.type=type;
    a.residentFlags=type==filename ? 1u : 0u;
    a.setValue(std::move(value));
    return a;
}
void Attribute::setValue(Bytes bytes) {
    check(!flags && !lowest,ENOTSUP,"unsupported attribute encoding");
    original.clear();
    value=std::move(bytes);
    runs.clear();
    external=false;
    logical=allocated=valid=0;
}
void Attribute::setRuns(Runs mapping,U64 len,U64 initialized,U64 cluster) {
    check(!flags && !lowest,ENOTSUP,"unsupported nonresident encoding");
    U64 total=0;
    for(auto r:mapping) {
        check(r.vcn==total && r.lcn!=hole && r.count!=0,EIO,"unmapped allocation");
        total=add(total,r.count);
    }
    auto bytes=mul(total,cluster);
    check(initialized<=len && len<=bytes && bytes<=INT64_MAX,EIO,"nonresident length");
    original.clear();value.clear();external=true;
    runs=std::move(mapping); allocated=bytes; logical=len;valid=initialized;
}

Bytes Attribute::representation() const {
    if(!original.empty()) return original;
    check(name.size()<=255 && type && type!=UINT32_MAX && !flags && !lowest,ENOTSUP,"attribute not writable");
    const U64 head=external?64:24;
    const U64 offset=up(head+name.size()*2,8);
    const auto encoded=external?packRuns(runs):Bytes{};
    const U64 length=external?encoded.size():value.size();
    check(length<=65536,ENOSPC,"resident value too long");
    Bytes result(up(offset+length,8));
    put32(result,0,type);
    put32(result,4,result.size());
    put8(result,8,external?1:0);
    put8(result,9,name.size());
    put16(result,10,head);
    put16(result,14,instance);
    putName(result,head,name);
    if(external) {
        const auto high=runs.empty()?UINT64_MAX:add(runs.back().vcn,runs.back().count)-1;
        put64(result,24,high);
        put16(result,32,offset);
        put64(result,40,allocated);
        put64(result,48,logical);
        put64(result,56,valid);
        copyIn(result,offset,encoded);
    } else {
        put32(result,16,length);
        put16(result,20,offset);
        put8(result,22,residentFlags);
        copyIn(result,offset,value);
    }
    return result;
}

Record Record::parse(const Geometry& g,View bytes,U64 expected) {
    check(bytes.size()==g.record,EIO,"unexpected FILE record length");
    auto plain=restore(bytes,"FILE");
    U64 first=read16(plain,20), used=read32(plain,24), length=read32(plain,28);
    auto usa=read16(plain,4);
    check(first>=48 && !(first%8) && usa>=42 && usa+U64(read16(plain,6))*2<=first &&
          used>=first+8 && used<=length && length==g.record,EIO,"invalid FILE boundaries");
    if(usa>=48) check(read32(plain,44)==std::uint32_t(expected),EIO,"wrong FILE slot");
    Record r;
    r.index=expected;
    r.prefix=copyOf(slice(plain,0,first));
    unsigned prev=0;
    std::set<unsigned> ids;
    for(U64 pos=first;within(used,pos,8);) {
        auto type=read32(plain,pos);
        if(type==UINT32_MAX) return r;
        auto size=read32(plain,pos+4);
        check(size>=24 && !(size%8) && within(used,pos,size) && type>=prev,EIO,"invalid FILE attribute");
        auto a=decodeAttribute(g,slice(plain,pos,size));
        check(ids.insert(a.instance).second,EIO,"duplicate attribute instance");
        if(a.type!=filename && !a.lowest)
            check(!r.find(a.type,a.name),EIO,"duplicate attribute stream");
        r.attrs.push_back(std::move(a));
        prev=type;
        pos+=size;
    }
    fail(EIO,"missing FILE terminator");
}

Record Record::fresh(const Geometry& g,U64 number,unsigned sequence,bool folder) {
    Record r;
    r.index=number;
    auto count=g.record/512+1;
    r.prefix.resize(up(48+count*2,8));
    copyText(r.prefix,0,"FILE");
    put16(r.prefix,4,48);put16(r.prefix,6,count);
    put16(r.prefix,16,sequence);put16(r.prefix,18,1);
    put16(r.prefix,20,r.prefix.size());put16(r.prefix,22,folder?3:1);
    put32(r.prefix,28,g.record);
    put32(r.prefix,44,number);
    return r;
}
Bytes Record::wire(const Geometry& g) const {
    Bytes plain(g.record);
    copyIn(plain,0,prefix);
    auto pos=prefix.size();
    for(auto& a:attrs) {
        auto encoded=a.representation();
        check(within(g.record,pos,encoded.size()+8),ENOSPC,"attribute list required");
        copyIn(plain,pos,encoded);
        pos+=encoded.size();
    }
    put32(plain,pos,UINT32_MAX);
    put32(plain,24,pos+8);
    return protect(plain);
}
bool Record::dosPair() const {
    if(links()!=2)return false;
    View primary,alias;
    for(const auto& a:attrs)if(a.type==filename){
        View k=a.value;
        if(a.external || a.flags || !a.name.empty() || k.size()<68 ||
           k.size()!=66+2u*read8(k,64))return false;
        if(read8(k,65)==1 && primary.empty())primary=k;
        else if(read8(k,65)==2 && alias.empty())alias=k;
        else return false;
    }
    if(primary.empty() || alias.empty() || read64(primary,0)!=read64(alias,0))return false;
    auto name=readName(alias,66,read8(alias,64));
    auto dot=name.find(u'.');
    if(name.size()>12 || name.find_first_of(u" /\\:*?\"<>|")!=name.npos)return false;
    if(dot==name.npos)return name.size()<=8;
    return dot>0 && dot<=8 && name.size()>dot+1 && name.size()<=dot+4 && dot==name.rfind(u'.');
}
const Attribute* Record::find(unsigned type,std::u16string_view name) const {
    for(auto& a:attrs) if(a.type==type && a.name==name) return &a;
    return nullptr;
}
Attribute* Record::find(unsigned type,std::u16string_view name) {
    return const_cast<Attribute*>(std::as_const(*this).find(type,name));
}
const Attribute& Record::need(unsigned type,std::u16string_view name) const {
    auto a=find(type,name);
    if(!a) fail(ENOENT,"attribute not present");
    return *a;
}
Attribute& Record::need(unsigned type,std::u16string_view name) {
    return const_cast<Attribute&>(std::as_const(*this).need(type,name));
}
void Record::insert(Attribute a) {
    check(a.type==filename || !find(a.type,a.name),EEXIST,"attribute already present");
    auto next=read16(prefix,40);
    check(next<65535,ENOSPC,"attribute IDs exhausted");
    a.original.clear();
    a.instance=next;
    put16(prefix,40,U64(next)+1);
    auto before=std::find_if(attrs.begin(),attrs.end(),[&](const Attribute& b){
        return b.type>a.type || (b.type==a.type && b.name>a.name);
    });
    attrs.insert(before,std::move(a));
}
void Record::erase(unsigned type,std::u16string_view name) {
    auto it=std::find_if(attrs.begin(),attrs.end(),[&](const Attribute& a){return a.type==type && a.name==name;});
    check(it!=attrs.end(),ENOENT,"cannot erase absent attribute");
    attrs.erase(it);
}
} // namespace db
