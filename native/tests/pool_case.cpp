#include "pool.hpp"
#include "check.hpp"
#include "test_device.hpp"
using namespace db;
// Synthetic allocation bitmap over a RAM overlay. The only usable run is
// outside the initial search range and straddles two bitmap regions.
static void distantSpace(Image& image) {
    RAMChanges copy(image);
    Observer journal;
    Stage tx(copy,journal);
    Inspector view(tx);
    constexpr U64 at=2*8192-128,n=256;
    if(view.g.blocks<4*8192)return;
    auto facts=audit(view);
    facts.dataStart=1;
    std::fill(facts.allocation.begin(),facts.allocation.end(),255);
    for(U64 i=0;i<n;++i){
        setBit(facts.allocation,at+i,false);
        setBit(facts.allocation,2*i+1,false);
    }
    facts.free=2*n;
    Pool pool(tx,view,std::move(facts));
    tx.start();pool.begin();
    CHECK(pool.contiguous(n,1)==at);
    CHECK(pool.contiguous(n,1)==at && pool.count()==2*n);
    auto first=pool.take(n,0,at);
    CHECK(first.size()==1 && first.front().lcn==at);
    pool.give(first);
    CHECK(!pool.contiguous(n,1));
    pool.cancel();tx.cancel();

    tx.start();pool.begin();
    CHECK(pool.contiguous(n,1)==at);
    auto second=pool.take(n,0,at);
    pool.give(second);
    CHECK(!pool.contiguous(n,1));
    tx.accept();pool.accept();tx.flush();pool.releaseCommitted();
    tx.start();pool.begin();
    CHECK(pool.contiguous(n,1)==at);
    pool.cancel();tx.cancel();
    std::cout<<"Distant free space, cancellation and quarantine OK\n";
}
// Check summaries against exhaustive search, including completely empty
// middle regions, a partial final region and isolated free bits at the front.
static void compareSearch(Image& image) {
    RAMChanges copy(image);
    Observer journal;
    Stage tx(copy,journal);
    Inspector view(tx);
    const U64 total=view.g.blocks;
    if(total<6*8192)return;
    auto facts=audit(view);
    const U64 reserve=ceilDiv(1024*1024,view.g.cluster);
    facts.dataStart=1;
    U64 random=7919;
    auto next=[&](){random=random*6364136223846793005ull+1;return random>>32;};
    for(unsigned sample=0;sample<24;++sample){
        std::fill(facts.allocation.begin(),facts.allocation.end(),255);
        for(U64 i=1;i<2*reserve;i+=2)setBit(facts.allocation,i,false);
        for(U64 i=12000;i<total;){
            U64 n=sample<2?total-12000:next()%11000+1;
            U64 end=std::min(i+n,total);
            if(sample==0 || (sample>1 && (next()&1)))
                for(U64 j=i;j<end;++j)setBit(facts.allocation,j,false);
            i=end;
        }
        U64 length=0,longest=0;
        facts.free=0;
        for(U64 i=1;i<total;++i){
            if(bit(facts.allocation,i))length=0;
            else {++facts.free;++length;longest=std::max(longest,length);}
        }
        Pool pool(tx,view,facts);
        tx.start();pool.begin();
        for(U64 n:{U64(2),U64(255),U64(8191),U64(8192),U64(8193),U64(16385),longest,longest+1}){
            auto pos=pool.contiguous(n,1);
            CHECK(bool(pos)==(n<=longest && n+reserve<=facts.free));
            if(pos){
                CHECK(*pos && within(total,*pos,n));
                for(U64 k=0;k<n;++k)CHECK(!bit(facts.allocation,*pos+k));
            }
        }
        pool.cancel();tx.cancel();
    }
    std::cout<<"Allocation summaries match exhaustive search on 24 bitmap layouts\n";
}
int main(int argc,char** argv){
    CHECK(argc==2);
    try {
        Image image(argv[1]);
        distantSpace(image);
        compareSearch(image);
        RAMChanges copy(image);
        Observer journal;
        Stage tx(copy,journal);
        Inspector view(tx);
        auto facts=audit(view);
        CHECK(facts.free>3004 && facts.live>=19);
        Pool pool(tx,view,std::move(facts));
        U64 before=pool.count();
        tx.start();pool.begin();
        auto a=pool.take(3000,0);
        auto b=pool.take(1,3000,a.back().lcn+a.back().count);
        CHECK(pool.count()==before-3001 && b.size()==1);
        pool.give(a);
        CHECK(pool.count()==before-1);
        auto c=pool.take(1,0,a[0].lcn);
        CHECK(c[0].lcn!=a[0].lcn);
        CHECK(pool.count()==before-2);
        pool.cancel();tx.cancel();
        CHECK(pool.count()==before && !tx.changed());
        REJECT(EIO,pool.begin();pool.give({{0,a[0].lcn,1}}));
        pool.cancel();
        // Simulate an allocation bitmap that declares the MFT itself free.
        auto bb=view.slot(6).need(dataType);
        auto addr=translate(view.g,bb,view.g.mft/8).physical;
        auto bits=copy.get(addr,1);
        setBit(bits,view.g.mft%8,false);
        copy.write(addr,bits);
        REJECT(EIO,audit(view));
        copy.reset();
        auto marker=copy.get(view.g.mirror*view.g.cluster,512);
        marker[100]^=1;
        copy.write(view.g.mirror*view.g.cluster,marker);
        REJECT(EIO,audit(view));
        copy.reset();
        auto file=view.slot(2).need(dataType);
        copy.write(translate(view.g,file,0).physical,Bytes{1,2,3,4});
        REJECT(EROFS,audit(view));
        std::cout<<"preflight, allocation rollback, late reuse quarantine, bitmap, mirror and log checks OK\n";
    }catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<"\n";return 1;}
}
