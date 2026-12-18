#include "pool.hpp"
#include "check.hpp"
#include "test_device.hpp"
using namespace db;
int main(int argc,char** argv){
    CHECK(argc==2);
    try {
        Image image(argv[1]);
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
