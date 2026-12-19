// SPDX-License-Identifier: MIT
// Read only the fixture's metadata. Simulated payloads and all their versions
// live in RAM. This measures correctness and I/O amplification, never SSD speed.
#include "interruption.hpp"
#include "ledger.hpp"
#include "journal_limits.hpp"
#include "writer.hpp"
#include <algorithm>
#include <sys/resource.h>
#include <iostream>
using namespace db;
namespace {
constexpr U64 MiB=1ull<<20, GiB=1024*MiB, extent=64*GiB;
constexpr U64 first=2*GiB, second=88*GiB, step=64*MiB;
// The formatter reserves metadata at the 1/8 and 1/2 marks.
U64 physical(U64 offset){return offset>=18*GiB && offset<first+extent ? offset+6*GiB:offset;}
struct Model:RAMChanges {
    using RAMChanges::RAMChanges;
    U64 payload=0,damage=hole;
    bool deny=true,patch=false;
    static constexpr auto cut=second+32*GiB;
    static void generate(U64 base,Out data){
        // Offset-dependent markers let the test distinguish both generations
        // and detect skips, transpositions and truncation at 32-bit boundaries.
        std::fill(data.begin(),data.end(),0);
        for(U64 p=0;p<data.size();p+=pageBytes) {
            auto off=base+p;
            if(!(off%MiB) || off%MiB==MiB-pageBytes) put64(data,p,off+1);
        }
    }
    void read(U64 at,Out dst)override {
        if((at>=first && within(18*GiB,at,dst.size())) ||
            (at>=24*GiB && within(72*GiB,at,dst.size())) ||
            (at>=second && within(second+extent,at,dst.size()))){
            if(deny)fail(EIO,"unexpected payload reread during streaming");
            payload+=dst.size();
            CHECK(at%pageBytes==0 && dst.size()%pageBytes==0);
            generate(at,dst);
            if(patch && at<=cut && cut-at<dst.size())dst[cut-at+73]=0x81;
            if(damage>=at && damage-at<dst.size())dst[damage-at]^=1;
            return;
        }
        RAMChanges::read(at,dst);
    }
    void readFile(U64 at,Out dst,U64,bool=false)override{read(at,dst);}
};
void stream(Ledger& journal,Model& disk,const Pages& same,U64 start,bool pair){
    const auto zero=digest(Page{});
    for(U64 at=start;at<start+extent;at+=step){
        Receipts receipts;
        for(U64 pos=at;pos<at+step;pos+=16*MiB){
            auto& item=receipts.emplace_back(Receipt{physical(pos),std::vector<Digest>(16*MiB/pageBytes,zero)});
            for(U64 i=0;i<16*MiB;i+=MiB){
                for(U64 delta:{U64(0),MiB-pageBytes}){
                    Page p{};
                    Model::generate(physical(pos+i+delta),p);
                    item.hashes[(i+delta)/pageBytes]=digest(p);
                }
            }
        }
        Releases freed;
        if(start==second && !pair)freed.push_back({physical(first+(at-start)),step});
        try{journal.prepare(same,receipts,freed);}
        catch(const Fault& e){
            std::cerr<<"stopped after "<<(at-start)/MiB<<" MiB: "<<e.what()<<'\n';
            throw;
        }
        journal.confirm();
    }
    CHECK(disk.payload==0);
    std::cout<<"PASS 64 GiB "<<(start==first?"create":pair?"additional independent file":"overwrite")<<" with no implicit payload reads\n"<<std::flush;
}
}
int main(int argc,char**argv)try{
    const bool pair=argc==3 && std::string_view(argv[2])=="--pair";
    CHECK(argc==2 || pair || (argc==3 && std::string_view(argv[2])=="--rotate"));
    const U64 live=pair?2*extent:extent;
    Image source(argv[1]);
    CHECK(source.capacity()==160*GiB);
    Model disk(source);
    Inspector fs(disk);
    auto empty=audit(fs);
    for(auto base:{first,second})for(U64 i=base;i<base+extent;i+=fs.g.cluster)
        CHECK(!bit(empty.allocation,physical(i)/fs.g.cluster));
    Home home;
    {
        Ledger log(home.folder,disk);
        log.recover();
        Writer writer(disk,log);
        writer.start();
        Pages same;
        disk.read(0,same[0].before);same[0].after=same[0].before;
        stream(log,disk,same,first,pair);
        stream(log,disk,same,second,pair);
        Pages edit;
        Model::generate(Model::cut,edit[Model::cut].before);
        edit[Model::cut].after=edit[Model::cut].before;
        edit[Model::cut].after[73]=0x81;
        log.prepare(edit,{},{});log.confirm();
        disk.patch=true;
        if(argc==3){
            // Follow two large streams with independent durable metadata
            // updates. Cross the real frame threshold, with no test knob
            // in the production ledger and no payload reads allowed.
            namespace fs=std::filesystem;
            auto count=[&]{
                size_t n=0;
                for(const auto& file:fs::recursive_directory_iterator(home.folder))
                    if(file.is_regular_file() && file.path().parent_path().filename()=="session")++n;
                return n;
            };
            CHECK(count()>=2048);
            for(unsigned i=0;i<journal_limits::frameCount-2048;++i){
                log.prepare(same,{},{});log.confirm();
            }
            CHECK(count()<512 && !disk.payload);
            std::cout<<"PASS wide automatic rotation retains "<<live/GiB<<" GiB and its partial edit without reread\n"<<std::flush;
        }
        // A small follow-up edit must not adopt an already corrupted neighbour.
        edit[Model::cut].before=edit[Model::cut].after;
        edit[Model::cut].before[81]^=1;
        REJECT(EIO,log.prepare(edit,{},{}));
        disk.deny=false;
        disk.damage=second+4*GiB+27;
        REJECT(EIO,log.verifyCommitted());
        disk.damage=hole;
        std::cout<<"PASS damaged stream rejected beyond 4 GiB\n"<<std::flush;
    }
    disk.payload=0;
    Ledger restart(home.folder,disk);
    auto proof=restart.recover();
    CHECK(proof.adoptDirty && proof.verified>=live/pageBytes && disk.payload==live);
    std::cout<<"PASS simulated restart verified every live byte of "<<live/GiB<<" GiB\n"<<std::flush;
    Writer writer(disk,restart);
    writer.start();
    disk.payload=0;
    writer.finish();
    CHECK(disk.payload==live && !restart.hasHistory());
    struct rusage usage{};
    CHECK(!getrusage(RUSAGE_SELF,&usage));
    std::cout<<"PASS clean close with all receipts checked, process peak "<<usage.ru_maxrss/MiB<<" MiB\n";
    return 0;
}catch(const Fault& e){
    std::cerr<<e.what()<<", error "<<e.number<<'\n';return 2;
}
