// SPDX-License-Identifier: MIT
#include "check.hpp"
#include <iostream>
#if __has_include("Policy.hpp")
#include "Policy.hpp"
using namespace direct;
int main() {
    for(const char* v:{"disk9s1","disk12s12","disk99s1"})CHECK(partition(v));
    for(const char* v:{"disk1s0","disk1s","disk11","disk1s2s1","disk1s1/../disk0","disk0s1","rdisk9s1",
                        "disk01s1","disk2s01","","disk1s-1","disk1s1\n","disk123456789s9999999999"})
        CHECK(!partition(v));
    MediaID good{"disk9s1","disk9", 901, 900, 512109121536, 1048576, 512, 0x100001};
    CHECK(good.coherent());
    for(unsigned i=0;i<9;++i){
        MediaID other=good;
        switch(i) {
        case 0:other.child="disk9";break;
        case 1:other.whole="disk1";break;
        case 2:other.media=0;break;
        case 3:other.parent=other.media;break;
        case 4:other.bytes=0;break;
        case 5:other.offset=0;break;
        case 6:other.sector=256;break;
        case 7:other.raw=0;break;
        case 8:other.bytes++;break;
        }
        CHECK(!(good==other) && !other.coherent());
    }
    MediaID reused=good;
    reused.media++;
    CHECK(reused.coherent() && !(reused==good));
    for(const char* bus:{"USB","PCI-Express","Thunderbolt"})CHECK(external("External",bus));
    for(const char* bus:{"Virtual Interface","Disk Image","Network",""})CHECK(!external("External",bus));
    CHECK(!external("Internal","USB"));
    CHECK(allowedContent("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7") && allowedContent("Windows_NTFS"));
    for(const char* v:{"Apple_APFS","EFI","Windows_RE","Microsoft Reserved","DOS_FAT_32",""})CHECK(!allowedContent(v));
    CHECK(available(Use::nativeReadOnly,Access::inspect));
    CHECK(available(Use::unmounted,Access::write));
    for(auto state:{Use::other,Use::unmounted,Use::nativeReadOnly,Use::unknown}){
        CHECK(available(state,Access::inspect)==(state==Use::nativeReadOnly));
        CHECK(available(state,Access::write)==(state==Use::unmounted));
    }
    for(auto name:{"Travel","A new drive","资料"})CHECK(volumeName(name));
    for(auto name:{"",".","..","System/Volumes","A:B",".secret","A\nB"," x","x ","A,B"})CHECK(!volumeName(name));
    CHECK(!volumeName(std::string(140,'x')));
    std::cout<<"PASS partition, immutable attachment identity, bus, label and mount-state gates\n";
}
#else
int main(){std::cerr<<"FAIL no automatic external NTFS admission policy\n";return 1;}
#endif
