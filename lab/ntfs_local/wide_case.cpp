// SPDX-License-Identifier: MIT
#include "check.hpp"
#if __has_include("wide.hpp")
#include "wide.hpp"
#include <set>
using namespace dbbench;
int main(){
    for(auto bytes:{64*MiB,1024*MiB,64*GiB}){
        auto items=layout(bytes,true);
        uint64_t sum=0;
        std::set<std::string> unique;
        for(auto& f:items){
            CHECK(f.length && unique.insert(f.group+"/"+f.name).second);
            CHECK(f.name.find('/')==f.name.npos && f.group.find('/')==f.group.npos);
            sum+=f.length;
        }
        CHECK(sum==bytes && items.size()>=80 && items.front().length<4096 && items.back().length>MiB);
    }
    auto large=layout(64*GiB,false);
    CHECK(large.size()==1 && large[0].length==68719476736ULL && parts(large[0].length)==16384);
    CHECK(parts(4194305)==2 && parts(0)==0);
    Slot slot;
    auto sample=[&](uint64_t id,unsigned pass,uint64_t offset){
        slot.prepare(id,pass,offset,block);
        slot.wait();
        CHECK(sha(slot.data(),block)==slot.hash);
        return slot.hash;
    };
    auto base=sample(1,0,0);
    CHECK(sample(1,0,0)==base && sample(1,1,0)!=base && sample(2,0,0)!=base);
    for(auto offset:{4*GiB,32*GiB,64*GiB-block})CHECK(sample(1,0,offset)!=base);
    auto old=slot.hash;
    slot.data()[32576]^=1;
    slot.compare(old,block);
    bool failed=false;
    try{slot.wait();}catch(const std::exception&){failed=true;}
    CHECK(failed);
    std::cout<<"PASS exact project totals, mixed layout, 64 GiB position-sensitive chunks and damage detection\n";
}
#else
int main(){std::cerr<<"FAIL no wide benchmark\n";return 1;}
#endif
