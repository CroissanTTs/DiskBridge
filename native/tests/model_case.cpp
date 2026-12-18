// SPDX-License-Identifier: MIT
// Deterministic black-box workload. Compare the entire visible namespace to
// ordinary byte vectors, including holes and growth after truncation.
#include "test_device.hpp"
#include "writer.hpp"
#include <random>
#include <set>
using namespace db;
namespace {
struct Example {
    U64 id;
    U64 folder;
    std::u16string name;
    Bytes data;
    Properties properties;
};
void matches(const Inspector& view,const Example& file){
    auto found=view.lookup(view.open(file.folder),file.name);
    CHECK(found.ref==file.id && found.name()==file.name);
    auto f=view.open(file.id);
    CHECK(view.belongs(f,file.folder,file.name));
    CHECK(view.get(f.need(dataType))==file.data);
    CHECK(xattrs(view,f)==file.properties);
    CHECK(read64(found.key,48)==file.data.size());
    CHECK(read64(found.key,40)==f.need(dataType).space());
    CHECK(read64(found.key,0)==file.folder);
    Bytes tail(43,0x27);
    U64 pos=file.data.size()>17 ? file.data.size()-17:0;
    auto n=view.readFile(f,pos,tail);
    CHECK(n==file.data.size()-pos && same(View(tail).first(n),View(file.data).subspan(pos)));
    CHECK(same(View(tail).subspan(n),Bytes(tail.size()-n,0x27)));
}
}

int main(int argc,char** argv){
    CHECK(argc==2 || argc==3);
    Image source(argv[1]);
    RAMChanges disk(source);
    Observer witness;
    U64 seed=argc>2?std::stoull(argv[2]):34006721;
    std::mt19937_64 generator(seed);
    U64 step=0;
    try {
        Writer v(disk,witness);
        v.start();
        std::array<U64,3> folders{};
        for(size_t i=0;i<folders.size();++i)
            folders[i]=v.create(v.root(),decode("模拟-"+std::to_string(i)),true);
        auto freeBefore=v.freeCount();
        std::vector<Example> files;
        auto name=[&]{return decode("FT-é-🌉-"+std::to_string(step)+".mov");};
        auto directory=[&]{return folders[generator()%folders.size()];};
        auto length=[&]() -> U64 {
            constexpr U64 choices[]={0,1,2,32,255,356,384,385,511,512,513,1023,1024,4095,4096,4097,65535,65536,65537,131072,131073,262147};
            return (generator()%2)?choices[generator()%std::size(choices)]:generator()%220000;
        };
        auto checkAll=[&](const Inspector& fs){
            for(auto& f:files)matches(fs,f);
            for(auto folder:folders){
                std::set<U64> need,got;
                for(auto& f:files)if(f.folder==folder)need.insert(f.id);
                for(auto& e:fs.directory(fs.open(folder)))CHECK(got.insert(e.ref).second);
                CHECK(need==got);
            }
        };
        for(step=0;step<1100;++step) {
            auto op=generator()%10;
            if(files.size()<12 || (op==0 && files.size()<36)){
                auto parent=directory();
                auto id=v.create(parent,name(),false);
                files.push_back({id,parent,name(),{},{}});
                matches(v.fs(),files.back());
                continue;
            }
            auto index=generator()%files.size();
            auto& file=files[index];
            if(std::getenv("MODEL_TRACE")){auto r=v.fs().open(file.id);std::cerr<<step<<" op="<<op<<" "<<encode(file.name)<<" size="<<file.data.size();for(auto& a:r.attrs)std::cerr<<" t"<<a.type<<"="<<a.representation().size()<<"/"<<a.runs.size();std::cerr<<std::endl;}
            if(op==1) {
                auto old=file.id;
                v.remove(file.folder,file.name,file.id);
                files.erase(files.begin()+std::ptrdiff_t(index));
                REJECT(ESTALE,v.fs().open(old));
            } else {
                if(op==2){
                    auto next=directory();
                    v.move(file.folder,file.name,file.id,next,name(),0);
                    file.folder=next;file.name=name();
                }else if(op<=4) {
                    auto n=length();
                    v.resize(file.id,n);
                    file.data.resize(n);
                }else if(op==5) {
                    std::string key="app.test." + std::to_string(generator()%3);
                    if(file.properties.contains(key) && (generator()%2)) {
                        v.setXattr(file.id,key,std::nullopt,0);
                        file.properties.erase(key);
                    }else{
                        Bytes value(generator()%1200,uint8_t(step));
                        v.setXattr(file.id,key,value,0);
                        file.properties[key]=value;
                    }
                }else if(op==6){
                    REJECT(EEXIST,v.create(file.folder,file.name,false));
                    REJECT(EINVAL,v.move(file.folder,file.name,file.id,directory(),u"NUL",0));
                    REJECT(EFBIG,v.update(file.id,{UINT64_MAX-1,123,456,789,999}));
                }else{
                    U64 at=length();
                    Bytes bytes(std::min<U64>(length(),196608));
                    for(auto& b:bytes)b=uint8_t(generator());
                    v.write(file.id,at,bytes);
                    if(!bytes.empty()){
                        file.data.resize(std::max<U64>(at+bytes.size(),file.data.size()));
                        copyIn(file.data,at,bytes);
                    }
                }
                matches(v.fs(),file);
            }
            if(!(step%41)) {
                v.sync();
                Inspector stable(disk);
                (void)audit(stable,true);
                checkAll(stable);
            }
        }
        checkAll(v.fs());
        for(auto& file:files)v.remove(file.folder,file.name,file.id);
        v.sync();
        CHECK(v.freeCount()<=freeBefore && freeBefore-v.freeCount()<=64);
        v.finish();
        Inspector finalView(disk);audit(finalView);
        for(auto folder:folders)CHECK(finalView.directory(finalView.open(folder)).empty());
        CHECK(witness.saves==witness.completions);
        std::cout<<step<<" randomized edits and reopen checks, seed "<<seed<<" OK\n";
    }catch(const Fault& e){
        std::cerr<<"seed "<<seed<<", step "<<step<<", "<<e.what()<<", errno "<<e.number<<std::endl;
        return 1;
    }
}
