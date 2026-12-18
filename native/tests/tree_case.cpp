#include "tree.hpp"
#include "test_device.hpp"
using namespace db;

int main(int argc,char** argv){
    CHECK(argc==2);
    try{
        Image image(argv[1]);RAMChanges raw(image);Observer log;
        Stage tx(raw,log); Inspector fs(tx); Pool pool(tx,fs,audit(fs));
        auto root=fs.slot(5);
        auto entries=fs.directory(root);
        size_t original=entries.size();
        for(unsigned i=0;i<3500;++i) {
            auto name=decode("test-"+std::to_string(i)+"-☃");
            Bytes key(66+2*name.size());
            put64(key,0,root.reference());
            put8(key,64,name.size());put8(key,65,1);putName(key,66,name);
            entries.push_back({reference(i+1000,2),key});
        }
        auto folder=Record::fresh(fs.g,500,1,true);
        folder.insert(newResident(indexRoot,directoryTree,emptyTree(fs)));
        for(auto size:std::vector<size_t>{0,1,15,45,82,3500+original,55,2,0}) {
            auto wanted=std::vector<Entry>(entries.begin(),entries.begin()+size);
            tx.start();pool.begin();
            writeTree(fs,tx,pool,folder,wanted);
            pool.accept();tx.accept();tx.flush();pool.releaseCommitted();
            auto wire=folder.wire(fs.g);
            auto reread=Record::parse(fs.g,wire,500);
            auto actual=fs.directory(reread);
            CHECK(actual.size()==wanted.size());
            if(size==3500+original){
                auto& bitmapAttr=reread.need(bitmap,directoryTree);
                auto mask=fs.get(bitmapAttr);
                mask.resize(mask.size()+1,1);
                bitmapAttr.setValue(mask);
                REJECT(EIO,fs.directory(reread));
            }
            auto sorted=[](auto a,auto b){return a.key<b.key;};
            std::sort(wanted.begin(),wanted.end(),sorted);
            std::sort(actual.begin(),actual.end(),sorted);
            for(size_t i=0;i<actual.size();++i) {
                CHECK(actual[i].key==wanted[i].key && actual[i].ref==wanted[i].ref);
            }
        }
        CHECK(audit(fs).free==pool.count());
        auto store=Record::fresh(fs.g,27,2,false);
        put16(store.prefix,22,9);
        store.insert(newResident(indexRoot,objectTree,{}));
        // Synthetic object table with GUID ordering across node boundaries.
        std::vector<Entry> mappings;
        for(unsigned i=0;i<3204;++i) {
            auto ref=reference(i+100,2);
            Bytes value(72,0x48);
            put32(value,0,i/2);put32(value,4,i%2);put64(value,16,ref);
            mappings.push_back({ref,std::move(value)});
        }
        for(size_t size:{0,2,56,286,3204,400,49,1,0}) {
            auto wanted=std::vector<Entry>(mappings.begin(),mappings.begin()+size);
            tx.start();pool.begin();
            writeObjectTree(fs,tx,pool,store,wanted);
            pool.accept();tx.accept();tx.flush();pool.releaseCommitted();
            auto reread=Record::parse(fs.g,store.wire(fs.g),27);
            auto actual=fs.objectIndex(reread);
            CHECK(actual.size()==wanted.size());
            for(size_t i=0;i<actual.size();++i)
                CHECK(actual[i].key==wanted[i].key && actual[i].ref==wanted[i].ref);
        }
        CHECK(audit(fs).free==pool.count());
        std::cout<<"index nodes, promotion, allocation shrink, binary keys OK\n";
    }catch(const Fault& f){std::cerr<<f.what()<<" "<<f.number<<"\n";return 1;}
}
