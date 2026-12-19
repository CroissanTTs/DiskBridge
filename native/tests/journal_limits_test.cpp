// SPDX-License-Identifier: MIT
#include "check.hpp"
#include "journal_limits.hpp"
#include <iostream>
using namespace db::journal_limits;
int main(){
    // The original log stopped to reread about 122 GiB on a 64 GiB file
    // followed by a 380-file project. Model the real trace at that point.
    CHECK(!due(5492,1793*MiB,40000));
    CHECK(!due(7980,2624*MiB,82000));
    CHECK(retain((128*1024+1024)*MiB/4096,22000));
    CHECK(!retain(160*1024*MiB/4096,22000));
    CHECK(!retain(100,100001));
    CHECK(due(0,byteLimit,0) && due(frameCount,0,0) && due(0,0,400000));
    CHECK(reserve>=byteLimit+retainedBytes+maxFrame+512*MiB);
    std::cout<<"PASS bounded dual 64 GiB working set and headroom for verified rotation\n";
}
