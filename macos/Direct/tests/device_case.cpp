// SPDX-License-Identifier: MIT
// Optional read-only integration check. Never opens a device or changes a mount.
#include "check.hpp"
#if __has_include("Device.hpp")
#include "Device.hpp"
using namespace direct;
int main(int argc,char**argv) {
    CHECK(!inspect("../disk9s1") && !inspect("disk0s1") && !inspect("disk99"));
    CHECK(!inspect("disk323232s1"));
    if(argc==1)return 0;
    CHECK(argc==2);
    auto a=inspect(argv[1]);
    CHECK(a && a->coherent());
    CHECK(inspect(argv[1])==a);
    auto where=mountOf(*a);
    CHECK(where.use==Use::other || where.use==Use::nativeReadOnly);
    CHECK(!where.path.empty());
    CHECK(!available(where.use,Access::write));
    CHECK(!descriptor(STDIN_FILENO,*a,Access::write));
    std::cout<<"PASS matched physical attachment. Already mounted, denied exclusive access. "
             <<"Apple native read-only="<<(where.use==Use::nativeReadOnly)<<"\n";
}
#else
int main(){std::cerr<<"FAIL missing read-only hardware gate\n";return 1;}
#endif
