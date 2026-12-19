// SPDX-License-Identifier: MIT
#include "writer.hpp"
#include "test_device.hpp"
using namespace db;
namespace {
Bytes sample(U64 length) {
    Bytes record(4096);
    copyText(record,0,"RSTR");
    put16(record,4,30);put16(record,6,9);
    put32(record,16,4096);put32(record,20,4096);
    put16(record,24,48);put16(record,26,1);put16(record,28,1);
    auto restart=Out(record).subspan(48);
    put64(restart,0,1024*1024+4096);
    put16(restart,8,1);put16(restart,10,65535);put16(restart,12,0);
    put16(restart,14,2);
    put32(restart,16,67-std::bit_width(length));
    put16(restart,20,224);put16(restart,22,64);
    put64(restart,24,length);put16(restart,36,48);put16(restart,38,64);
    auto client=restart.subspan(64);
    put64(client,0,1024*1024);put64(client,8,1024*1024+4096);
    put16(client,16,65535);put16(client,18,65535);
    put32(client,28,8);putName(client,32,u"NTFS");
    return record;
}
}
// The same guard must run for a clean mount and the virtual filesystem
// reconstructed by the recovery ledger. Only the disk overlay is modified.
static void systemMarkers(Image& src) {
    for (auto name : {u"BOOTMGR", u"PageFile.Sys", u"SWAPFILE.SYS", u"HiBerFil.syS", u"wiNDows"}) {
        RAMChanges copy(src);
        Observer witness;
        Writer writer(copy,witness);
        writer.start();
        bool windows=std::u16string_view(name)==u"wiNDows";
        auto top=writer.create(writer.root(),name,windows);
        if (windows) {
            writer.sync();
            (void)audit(Inspector(copy),true);
            writer.create(top,u"System32",true);
        }
        writer.sync();
        const auto before=copy.diff;
        REJECT(EROFS,audit(Inspector(copy),true));
        CHECK(before==copy.diff);
        writer.finish();
        REJECT(EROFS,audit(Inspector(copy)));
    }
    std::cout<<"Windows boot, paging and system markers reject clean and recovery views OK\n";
}
int main(int argc,char**argv) {
    CHECK(argc==2);
    Image src(argv[1]);
    RAMChanges disk(src);
    try {
        systemMarkers(src);
        Inspector base(disk);
        U64 marker=translate(base.g,base.mft.need(dataType),3*base.g.record).physical;
        auto volume=base.slot(3);
        auto& flags=volume.need(volumeInfo);
        auto stamp=flags.value;
        put16(stamp,10,128);flags.setValue(stamp);
        auto protectedRecord=volume.wire(base.g);
        disk.write(marker,protectedRecord);
        disk.write(base.g.mirror*base.g.cluster+3*base.g.record,protectedRecord);
        auto logfile=base.slot(2).need(dataType);
        auto first=translate(base.g,logfile,0).physical,second=translate(base.g,logfile,4096).physical;
        auto page=sample(logfile.size());
        auto guarded=protect(page);
        disk.write(first,guarded);
        disk.write(second,guarded);
        Inspector fs(disk);
        CHECK(fs.flags==128);
        audit(fs);
        for(auto basePos:{first,second}){
            for(U64 pos:{8,16,20,24,26,28,48+8,48+10,48+12,48+14,48+16,48+20,48+22,48+24,48+36,48+38,112+16,112+18,112+28,112+32}){
                auto corrupted=page;corrupted[pos]^=4;
                disk.write(basePos,protect(corrupted));
                REJECT(EROFS,audit(fs));
            }
            auto invalid=guarded;invalid[510]^=16;
            disk.write(basePos,invalid);
            REJECT(EROFS,audit(fs));
            auto unclean=page;put16(unclean,48+14,0);
            disk.write(basePos,protect(unclean));
            REJECT(EROFS,audit(fs));
            disk.write(basePos,guarded);
        }
        for(unsigned bits:{1,2,4,8,16,32,64,129,256,4096,16384,32768}) {
            fs.flags=bits;
            REJECT(EROFS,audit(fs));
        }
        Observer log;
        Writer writer(disk,log);writer.start();
        CHECK(Inspector(disk).flags==129);
        auto key=writer.create(writer.root(),u"测试.jpg",false);
        writer.write(key,0,Bytes(2049,0x29));
        writer.finish();
        Inspector after(disk);
        CHECK(after.flags==128 && after.get(after.open(key).need(dataType))==Bytes(2049,0x29));
        CHECK(disk.get(first,4096)==guarded && disk.get(second,4096)==guarded);
        audit(after);
        std::cout<<"Clean restart pages, invalid log states, preserved volume flags OK\n";
    }catch(const Fault& e){std::cerr<<e.what()<<" ("<<e.number<<")\n";return 1;}
}
