// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include <chrono>

namespace db {
// Match the menu's single-component policy. The volume label is independent
// of both DOS file names and any collision suffix assigned by the host.
void checkLabel(std::u16string_view label) {
    check(label.size()<=32,ENAMETOOLONG,"volume label too long");
    check(!label.empty() && label.front()!=u'-' && label.front()!=u'.' &&
          label.front()!=u' ' && label.back()!=u' ' && label.back()!=u'.',EINVAL,"volume label edges");
    (void)encode(label);
    for(char16_t c:label){
        constexpr std::u16string_view banned=u"<>:\"/\\|?*,";
        check(c>=32 && banned.find(c)==banned.npos && !(c>=0x7f && c<=0xa0) &&
              c!=0xad && c!=0x61c && c!=0x1680 && c!=0x180e && !(c>=0x2000 && c<=0x200f) &&
              !(c>=0x2028 && c<=0x202f) && !(c>=0x205f && c<=0x206f) && c!=0x3000 && c!=0xfeff,
              EINVAL,"unsupported volume label");
    }
}

void checkName(std::u16string_view name) {
    check(name.size()<=255,ENAMETOOLONG,"filename too long");
    check(!name.empty() && name.back()!=u'.' && name.back()!=u' ',EINVAL,"invalid filename suffix");
    (void)encode(name);
    for(char16_t c:name) {
        constexpr std::u16string_view banned=u"<>:\"/\\|?*";
        check(c>=32 && banned.find(c)==std::u16string_view::npos,EINVAL,"unsupported Windows filename");
    }
    auto base=std::u16string(name.substr(0,name.find(u'.')));
    while(!base.empty() && base.back()==u' ')base.pop_back();
    for(auto& c:base)if(c>=u'a' && c<=u'z')c=char16_t(c-32);
    for(auto device:{u"CON",u"PRN",u"AUX",u"NUL",u"CONIN$",u"CONOUT$"})
        check(base!=device,EINVAL,"reserved device name");
    if(base.size()==4 && (base.starts_with(u"COM") || base.starts_with(u"LPT")))
        check(std::u16string_view(u"123456789¹²³").find(base.back())==std::u16string_view::npos,
              EINVAL,"reserved device name");
}

U64 fileTimeNow() {
    auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return U64(ns/100+116444736000000000LL);
}

namespace {
View sid(View data,U64 offset) {
    check(offset>=8 && read8(data,offset)==1 && read8(data,offset+1)<=15,EIO,"invalid SID");
    return slice(data,offset,8+4u*read8(data,offset+1));
}
unsigned objectMask(unsigned access) {
    unsigned mask=access&0x0fffffff;
    if(access&0x80000000u)mask|=0x00120089;
    if(access&0x40000000u)mask|=0x00120116;
    if(access&0x20000000u)mask|=0x001200a0;
    if(access&0x10000000u)mask|=0x001f01ff;
    return mask;
}
}
// Limited to self-relative descriptors with a basic inheritable DACL.
// Reject SACLs, object-specific entries, propagation exceptions and
// unsupported inheritance rules before exposing any new object.
Bytes inheritBasicRights(View sd,bool isDir) {
    constexpr auto msg="unsupported inherited permissions";
    auto control=read16(sd,2);
    check(read8(sd,0)==1 && (control&0x8014)==0x8004 && !read32(sd,12),ENOTSUP,msg);
    auto owner=sid(sd,read32(sd,4)), group=sid(sd,read32(sd,8));
    U64 at=read32(sd,16);
    auto acl=slice(sd,at,read16(sd,at+2));
    check(at>=20 && read8(acl,0)==2,ENOTSUP,msg);
    U64 end=8;
    unsigned count=0;
    Bytes result(28);
    put8(result,0,1);put16(result,2,0x8404);put32(result,16,20);
    put8(result,20,2);
    for(unsigned i=0;i<read16(acl,4);++i) {
        auto ace=slice(acl,end,read16(acl,end+2));
        end+=ace.size();
        unsigned flags=read8(ace,1);
        check(read8(ace,0)<=1 && !(flags&~0x1bu) && ace.size()==8+sid(ace,8).size(),ENOTSUP,msg);
        if(!(flags&3u))continue;
        check((flags&3u)==3u,ENOTSUP,msg);
        U64 start=result.size();
        result.insert(result.end(),ace.begin(),ace.end());
        put8(result,start+1,isDir?19:16);
        put32(result,start+4,objectMask(read32(ace,4)));
        ++count;
    }
    check(count>0,ENOTSUP,msg);
    put16(result,22,result.size()-20);put16(result,24,count);
    put32(result,4,result.size()); result.insert(result.end(),owner.begin(),owner.end());
    put32(result,8,result.size()); result.insert(result.end(),group.begin(),group.end());
    return result;
}
} // namespace db
