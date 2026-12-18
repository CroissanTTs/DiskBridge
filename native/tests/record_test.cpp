#include "record.hpp"
#include "check.hpp"

using namespace db;
int main() {
    Geometry g;
    g.record=1024;g.cluster=4096;g.sector=512;g.blocks=1024;
    Record r=Record::fresh(g,77,9,false);
    r.insert(newResident(si,{},Bytes(72)));
    Bytes fname(80);put64(fname,0,reference(5,5));put8(fname,64,7);putName(fname,66,u"文件1.jpg");
    r.insert(newResident(filename,{},fname));
    r.insert(newResident(dataType,{},Bytes{1,4,7}));
    r.insert(newResident(dataType,u"user.tag",Bytes{19}));
    auto bytes=r.wire(g);
    auto back=Record::parse(g,bytes,77);
    CHECK(back.reference()==reference(77,9) && !back.directory());
    CHECK(back.need(dataType,u"user.tag").value==Bytes{19});
    CHECK(back.need(filename).residentFlags==1);
    CHECK(back.need(dataType).size()==3);
    REJECT(ENOENT,back.need(dataType,u"absent"));
    REJECT(EIO,Record::parse(g,bytes,78));
    bytes[510]^=1;
    REJECT(EIO,Record::parse(g,bytes,77));
    bytes[510]^=1;
    auto malformed=[&](unsigned pos,unsigned n) {
        Bytes p=restore(bytes,"FILE");
        put16(p,pos,n);
        return protect(p);
    };
    for(auto [at,n]:std::vector<std::pair<int,int>>{{20,0},{20,990},{60,0},{60,1280},{72,9999},{76,1},{76,9999}}) {
        REJECT(EIO,Record::parse(g,malformed(at,n),77));
    }
    auto duplicate=back;
    duplicate.need(dataType,u"user.tag").name.clear();
    duplicate.attrs.back().original.clear();
    REJECT(EIO,Record::parse(g,duplicate.wire(g),77));
    auto &a=back.need(dataType);
    a.setRuns({{0,17,6},{6,50,15}}, 81339, 81002,g.cluster);
    auto spread=Record::parse(g,back.wire(g),77);
    auto &mapped=spread.need(dataType);
    CHECK(mapped.external && mapped.allocated==21*4096 && mapped.logical==81339 && mapped.valid==81002);
    CHECK(mapped.runs==a.runs);
    mapped.setValue(Bytes(3500));
    REJECT(ENOSPC,spread.wire(g));
    CHECK(refIndex(reference(99999,65430))==99999 && refSerial(reference(99999,65430))==65430);
    REJECT(EOVERFLOW,reference(1ULL<<48,1));
    std::cout<<"MFT resident, nonresident, attribute bounds and references OK\n";
}
