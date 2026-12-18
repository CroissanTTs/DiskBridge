#include "layout.hpp"
#include "check.hpp"
#include <random>
using namespace db;
int main() {
    Bytes b(512);
    put16(b,11,512); b[13]=8;
    put64(b,40,524287); put64(b,48,4); put64(b,56,32767); b[64]=246; b[68]=1;
    put16(b,510,0xaa55);
    REJECT(EINVAL,Geometry::from(b,268435456));
    copyText(b,3,"NTFS    ");
    auto g=Geometry::from(b,268435456);
    CHECK(g.sector==512 && g.cluster==4096 && g.record==1024 && g.index==4096);
    CHECK(g.blocks==65535 && g.mft==4 && g.mirror==32767);
    auto large=b;large[13]=244;large[68]=244;put64(large,56,10);
    auto big=Geometry::from(large,268435456);
    CHECK(big.cluster==2097152 && big.record==1024 && big.index==4096);
    large[13]=243;REJECT(EINVAL,Geometry::from(large,268435456));
    large[13]=249;REJECT(EINVAL,Geometry::from(large,268435456));
    for(auto i:{11,13,64,68,510}) {
        auto bad=b; bad[i]=3; REJECT(EINVAL,Geometry::from(bad,268435456));
    }
    REJECT(EINVAL,Geometry::from(b,1024));
    REJECT(EIO,read64(b,507));
    REJECT(EIO,slice(b,UINT64_MAX,1));
    REJECT(EOVERFLOW,add(UINT64_MAX,1));
    REJECT(EOVERFLOW,mul(UINT64_MAX,3));
    CHECK(decode(encode(u"𠮷 & 资料\U0001f4f7"))==u"𠮷 & 资料\U0001f4f7");
    REJECT(EILSEQ,decode("\xc0\xaf"));
    REJECT(EILSEQ,decode("\xed\xa0\x80"));
    REJECT(EILSEQ,encode(std::u16string(1,0xdfff)));
    Bytes s(4096); copyText(s,0,"INDX"); put16(s,4,40); put16(s,6,9);
    put16(s,40,0xfffe); put16(s,510,0xabcd); put16(s,4094,0x3210);
    auto safe=protect(s);
    CHECK(read16(safe,40)==1 && read16(safe,510)==1);
    auto intact=restore(safe,"INDX");
    CHECK(read16(intact,510)==0xabcd && read16(intact,4094)==0x3210);
    safe[4095]^=1;
    REJECT(EIO,restore(safe,"INDX"));
    REJECT(EIO,restore(safe,"FILE"));
    put16(s,4,506);
    REJECT(EIO,protect(s));
    std::vector<Run> target={{0,2000,0x100},{0x100,13,2},{0x102,hole,50},{0x134,0xffff,1}};
    auto wire=packRuns(target);
    CHECK(unpackRuns(wire,0,0x135,100000)==target);
    for (size_t i=0; i<wire.size(); ++i) {
        REJECT(EIO, unpackRuns(std::span(wire).first(i),0,0x135,100000));
    }
    REJECT(EIO,unpackRuns(Bytes{0x11,3,0xff,0},0,3,50));
    REJECT(EIO,unpackRuns(Bytes{0x11,0,1,0},0,1,50));
    REJECT(EIO,unpackRuns(Bytes{0x11,5,0x30,0},0,5,50));
    REJECT(EIO,unpackRuns(Bytes{0x11,5,0x30,0},0,3,55));
    // Both VCN lengths and LCN deltas are signed, little endian. A
    // positive value with the high bit set needs a zero sign byte.
    CHECK(packRuns({{0,4,127}})==Bytes({0x11,127,4,0}));
    CHECK(packRuns({{0,4,128}})==Bytes({0x12,128,0,4,0}));
    CHECK(packRuns({{0,4,32768}})==Bytes({0x13,0,128,0,4,0}));
    REJECT(EIO,unpackRuns(Bytes{0x11,128,4,0},0,128,1000));
    REJECT(EIO,unpackRuns(Bytes{0x12,0,128,4,0},0,32768,100000));
    std::mt19937_64 rng(1729);
    for(unsigned i=0;i<10000;++i) {
        std::vector<Run> ranges;
        uint64_t end=0;
        for(unsigned j=0;j<9;++j) {
            auto len=(rng()%400000)+1;
            ranges.push_back({end, rng()%5 ? rng()%(1ull<<45) : hole, len});
            end+=len;
        }
        CHECK(unpackRuns(packRuns(ranges),0,end,1ull<<46)==ranges);
    }
    std::cout<<"geometry, bounds, UTF-16, sector tears, mapping pairs OK\n";
}
