// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include <set>

namespace db {
namespace {
struct Identifier {
    std::uint32_t hash;
    std::uint32_t id;
    auto operator<=>(const Identifier&)const=default;
};
constexpr U64 stripe=256*1024;
constexpr auto invalid="inconsistent NTFS security index";

// Follow the variable-width view index by security id ($SII) or by
// (descriptor checksum, id) ($SDH). The returned 20-byte value must agree
// across the two indexes and both on-disk copies of the descriptor.
Bytes address(const Inspector& fs,const Record& secure,Identifier query,bool paired){
    auto name=paired?u"$SDH":u"$SII";
    const auto& root=secure.need(indexRoot,name);
    check(!root.external && !root.flags && !read32(root.value,0) &&
          read32(root.value,4)==(paired?0x12u:0x10u) && read32(root.value,8)==fs.g.index,EIO,invalid);
    auto width=paired?8u:4u;
    auto node=copyOf(slice(root.value,16,root.value.size()-16));
    std::set<U64> seen;
    U64 minimum=16;
    for(unsigned level=0;level<=16;++level) {
        U64 first=read32(node,0),used=read32(node,4),total=read32(node,8);
        auto branch=read8(node,12);
        check(first>=minimum && first%8==0 && first<=used && used<=total && total<=node.size() &&
              branch<=1,EIO,invalid);
        U64 descend=hole;
        Identifier previous{};
        for(U64 pos=first;within(used,pos,16);){
            U64 length=read16(node,pos+8);
            auto flags=read16(node,pos+12);
            check(flags<=3 && (flags&1u)==branch && length>=16+8u*branch &&
                  !(length%8) && within(used,pos,length),EIO,invalid);
            auto item=slice(node,pos,length);
            bool end=(flags&2u)!=0;
            if(end)check(pos+length==used && !read16(item,10),EIO,invalid);
            if(!end) {
                U64 start=read16(item,0);
                check(read16(item,10)==width && read16(item,2)==20 && start>=16+width &&
                      within(length-8u*branch,start,20),EIO,invalid);
                Identifier key{paired?read32(item,16):0,read32(item,paired?20:16)};
                check(key>previous,EIO,invalid);
                previous=key;
                if(query==key)return copyOf(slice(item,start,20));
                if(query>key){pos+=length;continue;}
            }
            if(branch)descend=read64(item,length-8);
            break;
        }
        check(descend!=hole && seen.insert(descend).second,EIO,invalid);
        const auto& allocation=secure.need(indexStore,name);
        auto map=fs.get(secure.need(bitmap,name),1024*1024);
        U64 off=mul(descend,fs.indexUnit());
        check(!(off%fs.g.index) && bit(map,off/fs.g.index),EIO,invalid);
        Bytes bytes(fs.g.index);
        fs.range(allocation,off,bytes);
        auto page=restore(bytes,"INDX");
        check(read64(page,16)==descend && read16(page,4)>=40,EIO,invalid);
        minimum=read16(page,4)+2u*read16(page,6)-24;
        node=copyOf(View(page).subspan(24));
    }
    fail(EIO,invalid);
}
}

Bytes securityDescriptor(const Inspector& fs,const Record& item){
    const auto& standard=item.need(si);
    check(!standard.external && standard.value.size()>=48,EIO,invalid);
    auto id=standard.value.size()>=56?read32(standard.value,52):0;
    if(auto direct=item.find(security)){
        check(!id && !direct->flags,ENOTSUP,"ambiguous security reference");
        return fs.get(*direct,65536);
    }
    check(id>=256,ENOTSUP,"parent security descriptor unavailable");
    auto secure=fs.slot(9);
    check(secure.live() && !secure.base() && !secure.find(attrList),ENOTSUP,invalid);
    auto index=address(fs,secure,{0,id},false);
    auto checksum=read32(index,0);
    check(read32(index,4)==id && address(fs,secure,{checksum,id},true)==index,EIO,invalid);

    auto& store=secure.need(dataType,u"$SDS");
    U64 at=read64(index,8),length=read32(index,16);
    check(store.external && !store.flags && length>=40 && length<=65536+20 && !(length%4) &&
          !(at%16) && (at/stripe)%2==0 && length<=stripe-at%stripe &&
          within(store.valid,at,stripe+length),EIO,invalid);
    Bytes copy(length),alternate(length);
    fs.range(store,at,copy);fs.range(store,at+stripe,alternate);
    check(copy==alternate && same(View(copy).first(20),index),EIO,"security copies differ");
    auto value=View(copy).subspan(20);
    std::uint32_t sum=0;
    for(U64 i=0;i<value.size();i+=4)sum=std::rotl(sum,3)+read32(value,i);
    check(sum==checksum,EIO,"security record checksum differs");
    return copyOf(value);
}
} // namespace db
