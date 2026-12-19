// SPDX-License-Identifier: MIT
// Synthetic project layout and constant-memory I/O. No raw devices, ambient
// file names, global cache purge, compression or timer subtraction.
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <algorithm>
#include <vector>
#include <functional>
#include <cstdio>

namespace dbbench {
using U=uint64_t;
using Hash=std::array<uint8_t,32>;
constexpr U MiB=1ull<<20, GiB=1ull<<30, block=4*MiB;
inline U now(){return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}
inline void need(bool ok,const char* label){
    if(!ok)throw std::runtime_error(label);
}
inline void io(bool ok,const char* label){
    if(!ok)throw std::system_error(errno?errno:EIO,std::generic_category(),label);
}
inline Hash sha(const void* data,U n){
    Hash out{};
    need(n<=UINT32_MAX && CC_SHA256(data,CC_LONG(n),out.data()),"SHA-256 failed");
    return out;
}
inline std::string hex(const Hash& data){
    const char digits[]="0123456789abcdef";
    std::string s;
    for(auto b:data){s+=digits[b>>4];s+=digits[b&15];}
    return s;
}
inline U parts(U n){return n/block+(n%block!=0);}
struct Sample {
    std::string group,name;
    U id,length,inode=0;
    unsigned version=0;
    std::vector<Hash> hashes{};
    Hash proof()const{
        need(!hashes.empty() && hashes.size()==parts(length),"missing digest");
        return sha(hashes.data(),hashes.size()*sizeof(Hash));
    }
};
inline std::vector<Sample> layout(U total,bool project){
    need(total>=64*MiB && total<=64*GiB,"invalid test size");
    if(!project)return {{"单文件","连续数据.bin",1,total}};
    std::vector<Sample> files;
    U sum=0;
    auto add=[&](const char* folder,U length){
        U id=files.size()+1;
        files.push_back({folder,"asset-"+std::to_string(id)+".bin",id,length});
        sum+=length;
    };
    // Small and large versions exercise the same save patterns on different
    // media. Extensions accurately identify synthetic data, not fake documents.
    const bool big=total>=16*GiB;
    for(unsigned i=0;i<(big?160:48);++i)add("配置与源文件",1253+(i*9317)%32768);
    for(unsigned i=0;i<(big?96:24);++i)add("文档",40971+(i*187977)%(big?928000:158000));
    for(unsigned i=0;i<(big?64:12);++i)add("图像",153115+(i*333779)%(big?7750194:511811));
    for(unsigned i=0;i<(big?32:6);++i)add("模型",334287+(i*5888311)%(big?63200327:3110014));
    need(sum<total,"overfull project");
    for(unsigned left=big?28:4;left;--left){
        U length=(total-sum)/left;
        if(left>1)length-=length/16*((left*7)%6);
        add(left%2?"视频素材":"缓存数据",length);
    }
    need(sum==total,"inexact project length");
    return files;
}

// Three independent 4 MiB slots. Hash each exact block, retain only its
// expected digest. Waiting for the last hash is part of the elapsed time.
struct Slot {
    dispatch_group_t work=dispatch_group_create();
    std::vector<U> bytes=std::vector<U>(block/sizeof(U));
    Hash hash{},expected{};
    bool verify=false,failed=false;
    U length=0,key=0,at=0;
    Slot()=default;
    Slot(const Slot&)=delete;
    ~Slot(){
        dispatch_group_wait(work,DISPATCH_TIME_FOREVER);
#if !__has_feature(objc_arc)
        dispatch_release(work);
#endif
    }
    uint8_t* data(){return reinterpret_cast<uint8_t*>(bytes.data());}
    void wait(){
        dispatch_group_wait(work,DISPATCH_TIME_FOREVER);
        auto valid=!failed && (!verify || hash==expected);
        failed=false;verify=false;
        need(valid,"read-back digest mismatch");
    }
    static void run(void* p)noexcept{
        auto& slot=*static_cast<Slot*>(p);
        if(!slot.verify){
            auto* dst=slot.bytes.data();
            const auto salt=slot.key;
            const auto start=slot.at/8;
            for(U i=0;i<(slot.length+7)/8;++i){
                U value=(start+i)*0x9e3779b97f4a7c15ULL+salt;
                value=(value^(value>>30))*0xbf58476d1ce4e5b9ULL;
                value=(value^(value>>27))*0x94d049bb133111ebULL;
                dst[i]=value^(value>>31);
            }
        }
        slot.failed=!CC_SHA256(slot.data(),CC_LONG(slot.length),slot.hash.data());
    }
    void queue(){dispatch_group_async_f(work,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),this,run);}
    void prepare(U file,unsigned revision,U offset,U n){
        need(n && n<=block && offset%8==0,"invalid block");
        length=n;at=offset;
        key=(file*0x319ee4a1f5249963ULL)^((U(revision)+1)*0xb02593cf2189da73ULL);
        verify=false;queue();
    }
    void compare(Hash value,U n){
        need(n && n<=block,"invalid read length");
        length=n;expected=value;verify=true;queue();
    }
};
}
