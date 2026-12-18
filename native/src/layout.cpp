// SPDX-License-Identifier: MIT
#include "layout.hpp"

namespace db {
std::u16string readName(View b,U64 at,U64 len) {
    auto raw=slice(b,at,mul(len,2));
    std::u16string out(len,0);
    for(size_t i=0;i<len;++i) out[i]=char16_t(read16(raw,i*2));
    return out;
}
void putName(Out b,U64 at,std::u16string_view name) {
    auto raw=spanOut(b,at,mul(name.size(),2));
    for(size_t i=0;i<name.size();++i) put16(raw,i*2,name[i]);
}
std::string encode(std::u16string_view s) {
    std::string out;
    auto next=[&](unsigned c) { out.push_back(char(0x80|(c&63))); };
    for(size_t i=0;i<s.size();++i) {
        unsigned c=s[i];
        if(c>=0xd800 && c<0xe000) {
            check(c<0xdc00 && i+1<s.size() && s[i+1]>=0xdc00 && s[i+1]<0xe000,EILSEQ,"bad surrogate");
            c=0x10000u+((c-0xd800u)<<10u)+s[++i]-0xdc00u;
        }
        if(c<128) out.push_back(char(c));
        else if(c<2048) {out.push_back(char(0xc0|(c>>6))); next(c);}
        else if(c<65536) {out.push_back(char(0xe0|(c>>12))); next(c>>6);next(c);}
        else {out.push_back(char(0xf0|(c>>18))); next(c>>12);next(c>>6);next(c);}
    }
    return out;
}
std::u16string decode(std::string_view s) {
    std::u16string out;
    for(size_t i=0;i<s.size();) {
        unsigned c=std::uint8_t(s[i++]);
        if(c<128) {out.push_back(char16_t(c));continue;}
        check(c>=0xc2 && c<=0xf4,EILSEQ,"bad UTF-8 lead byte");
        unsigned n=c<224 ? 1u : (c<240 ? 2u:3u);
        c&=63u>>n;
        for(unsigned j=0;j<n;++j) {
            check(i<s.size(),EILSEQ,"short UTF-8");
            unsigned d=std::uint8_t(s[i++]);
            check((d&192)==128,EILSEQ,"bad UTF-8 continuation");
            c=(c<<6)|(d&63u);
        }
        check((n<2 || c>=0x800) && (n<3 || c>=0x10000) && (c<0xd800 || c>0xdfff) && c<=0x10ffff,
              EILSEQ,"invalid Unicode scalar");
        if(c>65535) {
            c-=65536;
            out.push_back(char16_t(0xd800+(c>>10)));
            c=0xdc00+(c&1023);
        }
        out.push_back(char16_t(c));
    }
    return out;
}

Geometry Geometry::from(View b,U64 bytes) {
    constexpr auto msg="invalid NTFS volume geometry";
    check(b.size()>=512 && has(b,3,"NTFS    ") && read16(b,510)==0xaa55 &&
          read16(b,14)==0 && read8(b,16)==0 && read32(b,32)==0,EINVAL,msg);
    Geometry g;
    g.sector=read16(b,11);
    const auto encoding=read8(b,13);
    // Large Windows 10 allocation units encode the negative log2 of
    // sectors per cluster. These volumes are exposed for reading only.
    U64 spc=encoding;
    if(encoding>128) {
        check(encoding>=244 && encoding<=248,EINVAL,msg);
        spc=U64(1)<<(256-encoding);
    }
    check(g.sector>=512 && g.sector<=4096 && std::has_single_bit(g.sector) &&
          std::has_single_bit(spc),EINVAL,msg);
    g.cluster=spc*g.sector;
    check(g.cluster<=2*1024*1024,EINVAL,msg);
    const auto unit=[&](U64 off) {
        auto count=read8(b,off);
        if(count>=128) {
            check(count>=240 && count<=247,EINVAL,msg);
            return U64(1)<<(256-count);
        }
        check(std::has_single_bit(count),EINVAL,msg);
        return U64(count*g.cluster);
    };
    g.record=unit(64); g.index=unit(68);
    check(g.record>=512 && g.record<=65536 && g.index>=512 && g.index<=65536,EINVAL,msg);
    g.sectors=read64(b,40);
    check(g.sectors<=bytes/g.sector && g.sectors>=32,EINVAL,msg);
    g.blocks=g.sectors/spc;
    g.mft=read64(b,48); g.mirror=read64(b,56); g.serial=read64(b,72);
    check(g.mft && g.mirror && g.mft!=g.mirror &&
          within(g.blocks,g.mft,ceilDiv(g.record,g.cluster)) &&
          within(g.blocks,g.mirror,ceilDiv(g.record,g.cluster)),EINVAL,msg);
    return g;
}

// A multi-sector update sequence occupies the first 512-byte stride. Tails
// are checked before any replacements, including on 4 KiB logical devices.
static U64 fixupPosition(View b) {
    check(!b.empty() && b.size()%512==0 && b.size()<=65536,EIO,"invalid metadata length");
    auto at=read16(b,4);
    auto count=read16(b,6);
    check(at>=8 && at%2==0 && size_t(count)==b.size()/512+1 &&
          within(510,at,U64(count)*2),EIO,"invalid update sequence");
    return at;
}
Bytes restore(View wire,std::string_view magic) {
    check(has(wire,0,magic),EIO,"wrong metadata signature");
    auto at=fixupPosition(wire);
    auto token=read16(wire,at);
    for(U64 i=1;i<=wire.size()/512;++i)
        check(read16(wire,512*i-2)==token,EIO,"interrupted metadata write");
    Bytes plain=copyOf(wire);
    for(U64 i=1;i<=wire.size()/512;++i)
        put16(plain,512*i-2,read16(wire,at+2*i));
    return plain;
}
Bytes protect(View plain) {
    auto at=fixupPosition(plain);
    U64 token=U64(read16(plain,at))+1;
    if(token>=65535) token=1;
    auto wire=copyOf(plain);
    put16(wire,at,token);
    for(U64 i=1;i<=plain.size()/512;++i) {
        put16(wire,at+2*i,read16(plain,512*i-2));
        put16(wire,512*i-2,token);
    }
    return wire;
}

Runs unpackRuns(View pairs,U64 start,U64 end,U64 blocks) {
    check(start<=end && blocks<=INT64_MAX,EIO,"invalid virtual bounds");
    Runs out;
    U64 pos=0, prev=0, cursor=start;
    auto number=[&](U64 count) {
        check(count>=1 && count<=8 && within(pairs.size(),pos,count),EIO,"bad mapping pair");
        U64 u=0;
        for(U64 j=0;j<count;++j) u|=U64(pairs[pos++])<<(8*j);
        return u;
    };
    for(;;) {
        unsigned header=read8(pairs,pos++);
        if(!header) break;
        U64 n=number(header&15);
        check(n && !(pairs[pos-1]&0x80u) && n<=end-cursor,EIO,"invalid extent length");
        U64 width=header>>4, at=hole;
        if(width) {
            auto delta=number(width);
            auto sign=U64(1)<<(width*8-1);
            if(delta&sign) {
                auto magnitude=(sign-(delta&(sign-1)));
                check(magnitude<=prev,EIO,"negative disk address");
                prev-=magnitude;
            } else {
                check(prev<blocks && delta<blocks-prev,EIO,"disk address overflow");
                prev+=delta;
            }
            at=prev;
            check(within(blocks,at,n),EIO,"extent outside volume");
        }
        check(out.size()<65536,EIO,"too many mapping pairs");
        out.push_back({cursor,at,n});
        cursor+=n;
    }
    check(cursor==end,EIO,"incomplete mapping pairs");
    return out;
}
Bytes packRuns(const Runs& ranges) {
    U64 prev=0,expected=ranges.empty()?0:ranges.front().vcn;
    Bytes bytes;
    auto append=[&](U64 value) {
        U64 n=0;
        do {
            auto last=std::uint8_t(value);
            bytes.push_back(last);++n;
            value=(value>>8) | ((value>>63) ? (U64(255)<<56) : 0);
            if(((value==0 && !(last&128)) || (value==UINT64_MAX && (last&128)))) break;
        } while(n<8);
        return n;
    };
    for(auto r:ranges) {
        check(r.count && r.count<=INT64_MAX && r.vcn==expected && (r.lcn==hole || r.lcn<=INT64_MAX),EIO,"invalid extent");
        expected=add(expected,r.count);
        auto p=bytes.size(); bytes.push_back(0);
        auto n=append(r.count);
        if(r.lcn!=hole) { n|=append(r.lcn-prev)<<4; prev=r.lcn; }
        bytes[p]=std::uint8_t(n);
    }
    bytes.push_back(0);
    return bytes;
}

} // namespace db
