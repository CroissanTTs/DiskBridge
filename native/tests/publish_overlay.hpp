// SPDX-License-Identifier: MIT
#pragma once
#include "test_device.hpp"

namespace db {
// Only create a new, bounded, private regular-file clone. Never replace a path.
inline void publishOverlay(RAMChanges& disk,const char* name){
    CHECK(disk.capacity()<=1024ull*1024*1024);
    auto fd=open(name,O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC|O_RDWR,0600);
    CHECK(fd>=0);
    CHECK(ftruncate(fd,off_t(disk.capacity()))==0);
    for(U64 pos=0;pos<disk.capacity();) {
        U64 n=std::min<U64>(1024*1024,disk.capacity()-pos);
        Bytes bytes=disk.base.get(pos,n);
        if(std::any_of(bytes.begin(),bytes.end(),[](auto c){return c!=0;}))
            CHECK(pwrite(fd,bytes.data(),n,off_t(pos))==ssize_t(n));
        pos+=n;
    }
    for(auto& [pos,bytes]:disk.diff)
        CHECK(pwrite(fd,bytes.data(),bytes.size(),off_t(pos))==ssize_t(bytes.size()));
    CHECK(fsync(fd)==0 && close(fd)==0);
}
} // namespace db
