// SPDX-License-Identifier: MIT
// Read-only input. All device writes, including torn writes, use RAM pages.
#include "db_bridge.h"
#include "Rename.hpp"
#include "interruption.hpp"
#include "pool.hpp"
#include <mutex>

namespace {
using namespace db;
constexpr char nextName[]="资料备份 2026";
using Session=std::unique_ptr<DBVolume,decltype(&db_drop)>;
struct Mock {
    Home home;
    RAMChanges disk;
    std::mutex lock;
    unsigned writes=0,flushes=0,failWrite=0,failFlush=0;
    bool torn=false;
    DBDevice io{};
    char token[65]{};
    explicit Mock(Image& input):disk(input) {
        io.context=this;
        io.capacity=disk.capacity();
        io.sector=uint32_t(Inspector(disk).g.sector);
        io.read=[](void* p,uint64_t at,uint8_t* b,size_t n) {
            auto& m=*static_cast<Mock*>(p);
            std::lock_guard held(m.lock);
            CHECK(n && !((at|n)%m.io.sector));
            m.disk.read(at,Out(b,n));
            return 0;
        };
        io.write=[](void* p,uint64_t at,const uint8_t* b,size_t n) {
            auto& m=*static_cast<Mock*>(p);
            std::lock_guard held(m.lock);
            CHECK(n && !((at|n)%m.io.sector));
            if(++m.writes==m.failWrite){
                if(m.torn){
                    // For 1 KiB records, slot 3 starts 3072 bytes into a
                    // page. A fixed 512-byte prefix would change nothing.
                    auto old=m.disk.get(at,n);
                    size_t offset=0;
                    while(offset<n && !std::memcmp(old.data()+offset,b+offset,512))offset+=512;
                    CHECK(offset<n);
                    m.disk.write(at+offset,View(b+offset,512));
                    auto partial=m.disk.get(at,n);
                    CHECK(old!=partial && std::memcmp(partial.data(),b,n)!=0);
                }
                return EIO;
            }
            m.disk.write(at,View(b,n));
            return 0;
        };
        io.flush=[](void* p) {
            auto& m=*static_cast<Mock*>(p);
            return ++m.flushes==m.failFlush?EIO:0;
        };
        char display[128]{};
        CHECK(!db_identify(&io,token,sizeof token,display,sizeof display));
    }
    Session open(bool ro=false){
        DBVolume* v=nullptr;
        CHECK(!db_mount(&io,token,ro?nullptr:home.folder.c_str(),2,&v));
        return Session(v,db_drop);
    }
    void checkImage(std::string_view label){
        Inspector view(disk);
        CHECK(encode(view.label)==label && !view.dirty());
        audit(view);
        auto e=view.lookup(view.slot(5),u"payload.bin");
        auto bytes=view.get(view.open(e.ref).need(dataType));
        CHECK(bytes.size()==4101);
        for(unsigned i=0;i<4096;i++)CHECK(bytes[i]==uint8_t(i%256));
        CHECK(has(bytes,4096,"proof"));
    }
    void exportImage(){
        const int fd=openat(AT_FDCWD,"renamed.img",O_WRONLY|O_CREAT|O_CLOEXEC|O_EXCL|O_NOFOLLOW,0600);
        CHECK(fd>=0);
        auto all=disk.get(0,disk.capacity());
        CHECK(write(fd,all.data(),all.size())==ssize_t(all.size()) && !close(fd));
    }
};
std::string label(DBVolume* v){
    char text[128]{};
    CHECK(!db_label(v,text,sizeof text));
    return text;
}
void fault(Image& input,const char* old,unsigned write,unsigned flush,bool torn){
    Mock m(input);
    m.failWrite=write;m.failFlush=flush;m.torn=torn;
    {
        auto session=m.open();
        CHECK(!db_finish(session.get()));
        CHECK(db_rename_closed(session.get(),old,nextName)==EIO);
    }
    m.failWrite=m.failFlush=0;
    {
        auto io=m.io;io.write=nullptr;io.flush=nullptr;
        auto review=db_review(&io,m.token,m.home.folder.c_str());
        CHECK(!review || review==ENOENT);
        auto session=m.open();
        auto raw=label(session.get());
        CHECK(raw==old || raw==nextName);
        CHECK(!db_finish(session.get()));
        m.checkImage(raw);
    }
}
void checkNames(){
    CHECK(!db_check_label("Data") && !db_check_label("工程 2026"));
    for(auto bad:{"",".hidden","-flag"," trailing","end ","end.","bad\nline","A/B","A:B","A,B",
                  "A\\B","?","*","|","\"","<",">","\x7F","a\u202Eb","\u200B","\xC0\x80","\xED\xA0\x80"})
        CHECK(db_check_label(bad));
    CHECK(db_check_label(std::string(33,'X').c_str())==ENAMETOOLONG);
    CHECK(!db_check_label((std::string(30,'X')+"🌉").c_str()));
    CHECK(db_check_label((std::string(31,'X')+"🌉").c_str())==ENAMETOOLONG);
}
void changedMedia(Image& input,const char* old){
    for(int mode=0;mode<4;++mode){
        Mock m(input);
        auto session=m.open();
        CHECK(!db_finish(session.get()) && !m.writes);
        Inspector fs(m.disk);
        const auto& g=fs.g;
        const U64 main=g.mft*g.cluster+3*g.record,mirror=g.mirror*g.cluster+3*g.record;
        if(mode==0){
            auto boot=m.disk.get(0,512);
            boot[72]^=1;
            m.disk.write(0,boot);
        }else if(mode==1){
            auto copy=m.disk.get(mirror,g.record);
            copy[96]^=1;
            m.disk.write(mirror,copy);
        }else{
            auto item=fs.slot(3);
            if(mode==2){
                auto& info=item.need(volumeInfo);
                auto data=info.value;
                put16(data,10,fs.flags|1);
                info.setValue(std::move(data));
            }else{
                Bytes changed(8);
                putName(changed,0,u"Gone");
                if(auto* name=item.find(volumeLabel))name->setValue(std::move(changed));
                else item.insert(newResident(volumeLabel,{},std::move(changed)));
            }
            auto data=item.wire(g);
            m.disk.write(main,data);
            m.disk.write(mirror,data);
        }
        auto snapshot=m.disk.diff;
        const int errors[]={ESTALE,EIO,EROFS,ESTALE};
        CHECK(db_rename_closed(session.get(),old,nextName)==errors[mode]);
        CHECK(!m.writes && !m.flushes && snapshot==m.disk.diff);
    }
}
void checkFrame(){
    std::array<uint8_t,194> data{};
    data[0]=3;data[1]=sizeof(nextName)-1;
    std::memcpy(data.data()+2,"Old",3);
    std::memcpy(data.data()+5,nextName,sizeof(nextName)-1);
    auto read=[&](size_t size){
        int p[2]{};
        CHECK(!pipe(p));
        CHECK(write(p[1],data.data(),size)==ssize_t(size));
        auto request=direct::LabelChange::receive(p[0]);
        close(p[0]);close(p[1]);
        return request;
    };
    CHECK(!read(1) && !read(193));
    auto change=read(194);
    CHECK(change && change->before=="Old" && change->after==nextName);
    data.back()='e';CHECK(!read(194));data.back()=0;
    data[0]=200;CHECK(!read(194));data[0]=3;
    data[5]='\0';CHECK(!read(194));
    data[5]='/';CHECK(!read(194));
    data[5]='p';data[6]='e';data[7]='r';
    CHECK(read(194)); // command bytes in a label are data
    data={};data[1]=1;data[2]='A';
    CHECK(read(194)->before.empty());
    data[0]=1;data[3]='A';CHECK(!read(194));
}
}
int main(int argc,char**argv){
    CHECK(argc==3 && getuid()>0);
    checkNames();
    checkFrame();
    Image input("base.img");
    CHECK(input.capacity()==(64u<<20));
    const char* old=argv[2];
    changedMedia(input,old);
    Mock m(input);
    CHECK(std::to_string(m.io.sector)==argv[1]);
    m.checkImage(old);
    {
        auto ro=m.open(true);
        CHECK(!db_finish(ro.get()));
        CHECK(db_rename_closed(ro.get(),old,nextName)==EROFS);
    }
    {
        auto session=m.open();
        auto v=session.get();
        CHECK(label(v)==old);
        CHECK(db_rename_closed(v,old,nextName)==EBUSY);
        CHECK(!db_finish(v));
        CHECK(db_rename_closed(v,"Different",nextName)==ESTALE);
        CHECK(db_rename_closed(v,old,"../bad")==EINVAL);
        if(*old)CHECK(!db_rename_closed(v,old,old));
        CHECK(!m.writes && !m.flushes);
        CHECK(!db_rename_closed(v,old,nextName));
        CHECK(db_rename_closed(v,nextName,"Repeat")==EBUSY);
    }
    m.checkImage(nextName);
    m.exportImage();
    auto writes=m.writes,flushes=m.flushes;
    CHECK(writes>=6 && flushes>=3);
    for(unsigned i=1;i<=writes;++i)for(bool split:{false,true})fault(input,old,i,0,split);
    for(unsigned i=1;i<=flushes;++i)fault(input,old,0,i,false);
    // Also finish a session which already committed file writes, then rename
    // it twice on separate admissions, including the maximum UTF-16 length.
    const auto full=encode(std::u16string(32,u'备'));
    {
        auto session=m.open();
        DBState s{};DBEntry e{};
        CHECK(!db_state(session.get(),&s) && !db_create(session.get(),s.root,"kept",0,nullptr,&e));
        CHECK(db_rename_closed(session.get(),nextName,full.c_str())==EBUSY);
        CHECK(!db_finish(session.get()));
        CHECK(!db_rename_closed(session.get(),nextName,full.c_str()));
    }
    {
        auto session=m.open();
        CHECK(label(session.get())==full);
        DBState s{};DBEntry e{};char name[32]{};
        CHECK(!db_state(session.get(),&s) && !db_lookup(session.get(),s.root,"kept",&e,name,sizeof name));
        CHECK(!db_finish(session.get()) && !db_rename_closed(session.get(),full.c_str(),"X"));
    }
    m.checkImage("X");
    std::cout<<"PASS label, guard, prior save, reopen and "<<2*writes+flushes<<" injected write/sync errors\n";
}
