// SPDX-License-Identifier: MIT
#include "check.hpp"
#include <cstdlib>
#include <iostream>
#if __has_include("TrialTiming.hpp")
#include "TrialTiming.hpp"
using namespace direct;
int main(){
    char root[]="/private/tmp/db-timing-XXXXXX";
    CHECK(mkdtemp(root));
    CHECK(!timingFile("/private/tmp"));
    OwnedFD dir(open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    CHECK(dir.fd>=0);
    auto sink=timingFile(root);
    CHECK(sink && !timingFile(root));
    struct stat st{};
    constexpr auto name="trial-groups.log";
    CHECK(fstat(fileno(sink.get()),&st)==0 && S_ISREG(st.st_mode) && st.st_nlink==1 && !(st.st_mode&0077));
    CHECK(unlinkat(dir.fd,name,0)==0);
    CHECK(!symlinkat("unknown",dir.fd,name) && !timingFile(root));
    CHECK(!unlinkat(dir.fd,name,0));
    CHECK(!rmdir(root));
    std::cout<<"PASS trial timings restricted to new files in the private journal root\n";
}
#else
int main(){std::cerr<<"Missing private trial timing target\n";return 1;}
#endif
