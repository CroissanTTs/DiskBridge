// SPDX-License-Identifier: MIT
#include "check.hpp"
#if __has_include("Lease.hpp")
#include "Lease.hpp"
using namespace direct;
int main(){
    MediaID disk{"disk9s1","disk9",902,901,512000000000,1048576,512,0x101};
    Session s;
    CHECK(!s.next(disk,Access::write));
    CHECK(s.next(disk,Access::inspect));
    CHECK(s.accept(disk,Access::inspect,{Use::nativeReadOnly,"/Volumes/旅行"}));
    CHECK(!s.next(disk,Access::inspect));
    auto other=disk;
    ++other.parent;
    CHECK(!s.next(other,Access::write));
    CHECK(!s.accept(disk,Access::write,{Use::other,"/Volumes/旅行"}));
    CHECK(s.next(disk,Access::write));
    CHECK(s.accept(disk,Access::write,{Use::unmounted,{}}) && s.name=="旅行");
    CHECK(!s.next(disk,Access::write) && !s.next(disk,Access::inspect));
    CHECK(!Session{}.accept(disk,Access::inspect,{Use::nativeReadOnly,"/Volumes/../x"}));
    auto msg=request(disk,Access::inspect);
    CHECK(decode(msg,disk)==Access::inspect);
    CHECK(!decode(msg,other));
    xpc_dictionary_set_string(msg,"path","/dev/disk0");
    CHECK(!decode(msg,disk));
    xpc_release(msg);
    msg=request(disk,Access::write);
    xpc_dictionary_set_string(msg,"bsd","disk9s1/../../dev/disk0");
    CHECK(!decode(msg,disk));
    xpc_release(msg);
    msg=releasePoint(disk);
    CHECK(releasing(msg,disk) && !releasing(msg,other) && !decode(msg,disk));
    xpc_dictionary_set_string(msg,"path","/Volumes/Data");
    CHECK(!releasing(msg,disk));
    xpc_release(msg);
    char tmp[]="./owned-test-XXXXXX";
    auto path=mkdtemp(tmp);
    CHECK(path);
    OwnedFD dir(open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    CHECK(dir.fd>=0 && !mkdirat(dir.fd,"Data",0700));
    {
        MountPoint pt;
        CHECK(!pt.reserve(dir.fd,"../invalid",getuid()));
        CHECK(pt.reserve(dir.fd,"Data",getuid()) && pt.name=="Data 1");
        CHECK(!pt.reserve(dir.fd,"Other",getuid()));
        CHECK(!renameat(dir.fd,"Data 1",dir.fd,"Old"));
        CHECK(!mkdirat(dir.fd,"Data 1",0700));
        CHECK(!pt.remove()); // Never delete a substituted directory.
    }
    CHECK(!unlinkat(dir.fd,"Data 1",AT_REMOVEDIR));
    CHECK(!unlinkat(dir.fd,"Old",AT_REMOVEDIR));
    CHECK(!unlinkat(dir.fd,"Data",AT_REMOVEDIR));
    {
        MountPoint pt;
        CHECK(pt.reserve(dir.fd,"Data",getuid()));
        CHECK(pt.name=="Data" && pt.remove());
    }
    CHECK(!rmdir(path));
    std::cout<<"PASS broker sequence, device swap, strict IPC request, safe mount point cleanup\n";
}
#else
int main(){std::cerr<<"FAIL missing external partition lease\n";return 1;}
#endif
