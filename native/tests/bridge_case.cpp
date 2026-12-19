// SPDX-License-Identifier: MIT
#include "db_bridge.h"
#include "test_device.hpp"
#include "pool.hpp"
#include <filesystem>
#include <mutex>
#include <set>
using namespace db;
namespace path=std::filesystem;
struct MockVolume {
    RAMChanges disk;
    std::mutex lock;
    U64 sector;
    explicit MockVolume(Image& img):disk(img),sector(Inspector(disk).g.sector){}
    DBDevice callbacks(){
        DBDevice d{};
        d.context=this;d.capacity=disk.capacity();d.sector=uint32_t(sector);
        d.read=[](void* ctx,uint64_t offset,uint8_t* b,size_t n){
            auto& v=*static_cast<MockVolume*>(ctx);
            std::lock_guard held(v.lock);
            CHECK(n && !(offset%v.sector) && !(n%v.sector) && n<=1024*1024);
            v.disk.read(offset,Out(b,n));return 0;
        };
        d.write=[](void* ctx,uint64_t offset,const uint8_t* b,size_t n){
            auto& v=*static_cast<MockVolume*>(ctx);
            std::lock_guard held(v.lock);
            CHECK(n && !(offset%v.sector) && !(n%v.sector) && n<=1024*1024);
            v.disk.write(offset,View(b,n));return 0;
        };
        d.flush=[](void*){return 0;};
        return d;
    }
};
struct Temp {
    std::string folder=(path::temp_directory_path()/"db-shim-XXXXXX").string();
    Temp(){CHECK(mkdtemp(folder.data()));}
    ~Temp(){path::remove_all(folder);}
};
int main(int argc,char** argv) {
    CHECK(argc==2);
    Image original(argv[1]);
    MockVolume device(original);
    Temp tmp;
    DBDevice io=device.callbacks();
    char digest[65]{},label[1024]{},actual[1024]{};
    CHECK(!db_identify(&io,digest,sizeof(digest),label,sizeof(label)));
    CHECK(strlen(digest)==64 && *label);
    DBVolume* session=nullptr;
    CHECK(db_mount(&io,"wrong identifier",tmp.folder.c_str(),4,&session)==ESTALE && !session);
    DBState state{};
    DBEntry file{};
    DBDevice readOnly=io;readOnly.write=nullptr;readOnly.flush=nullptr;
    CHECK(db_review(&io,digest,tmp.folder.c_str())==EINVAL);
    CHECK(db_review(&readOnly,digest,tmp.folder.c_str())==ENOENT);
    CHECK(path::is_empty(tmp.folder));
    CHECK(!db_mount(&io,digest,nullptr,3,&session));
#ifdef DISKBRIDGE_QUEUE_TRIAL
    CHECK(db_trial_queue(session,4,1<<20)==EBUSY);
#endif
    CHECK(!db_state(session,&state) && !state.writable && !state.started && !state.stopped);
    CHECK(!db_preflight(session));
    CHECK(!db_readable(session));
    {
        const auto fs=Inspector(device.disk);
        const auto position=fs.g.sector*fs.g.sectors+72;
        auto old=device.disk.get(position,1);
        device.disk.write(position,Bytes{uint8_t(old[0]^1u)});
        auto before=device.disk.diff;
        CHECK(!db_readable(session));
        CHECK(db_preflight(session)==EIO);
        CHECK(device.disk.diff==before);
        CHECK(db_create(session,state.root,"never",0,nullptr,&file)==EROFS);
        device.disk.reset();
    }
    CHECK(db_create(session,state.root,"deny",0,nullptr,&file)==EROFS);
    CHECK(db_lookup(session,state.root,"$MFT",&file,actual,sizeof(actual))==ENOENT);
    CHECK(!db_finish(session));
    db_drop(session);
    CHECK(device.disk.diff.empty());
    auto ro=io;ro.write=nullptr;
    CHECK(db_mount(&ro,digest,tmp.folder.c_str(),3,&session)==EROFS && !session);
    CHECK(!db_mount(&io,digest,tmp.folder.c_str(),4,&session));
    CHECK(!db_state(session,&state) && state.writable && !state.started && !state.stopped);
    CHECK(device.disk.diff.empty());
    DBUpdates cfg{UINT64_MAX-1,UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,0};
    CHECK(db_create(session,state.root,"rollback",0,&cfg,&file)==EFBIG);
    CHECK(db_lookup(session,state.root,"rollback",&file,actual,sizeof(actual))==ENOENT);
    DBEntry sub{};
    CHECK(!db_create(session,state.root,"资料",1,nullptr,&sub) && sub.directory);
    cfg.size=2*1024*1024+19;cfg.birth=130000000010000000;
    CHECK(!db_create(session,sub.ref,"Camera.MOV",0,&cfg,&file));
    CHECK(file.length==cfg.size && file.parent==sub.ref && file.birth==cfg.birth);
    DBEntry found{};
    CHECK(!db_lookup(session,sub.ref,"camera.mov",&found,actual,sizeof(actual)));
    CHECK(found.ref==file.ref && std::string(actual)=="Camera.MOV");
    uint8_t buffer[128]{};
    size_t gotten=0;
    CHECK(!db_read(session,file.ref,19,buffer,128,&gotten) && gotten==128 && same(buffer,Bytes(128)));
    Bytes payload(file.length,37);payload.back()=55;
    CHECK(!db_write(session,file.ref,0,payload.data(),payload.size()));
#ifdef DISKBRIDGE_QUEUE_TRIAL
    CHECK(db_trial_queue(session,6,1<<20)==EBUSY);
    CHECK(!db_sync(session));
    CHECK(db_trial_queue(session,1,5000)==EINVAL);
    CHECK(db_trial_queue_mode(session,6,1<<20,2)==EINVAL);
    DBMetrics before{},after{};
    CHECK(!db_metrics(session,&before));
    CHECK(!db_trial_queue(session,8,1<<18));
    CHECK(!db_metrics(session,&after));
    CHECK(before.streamed==after.streamed && before.barriers==after.barriers);
    CHECK(!db_write(session,file.ref,0,payload.data(),payload.size()));
    CHECK(!db_sync(session));
    CHECK(!db_trial_queue(session,2,1<<19));
#endif
    CHECK(!db_read(session,file.ref,file.length-11,buffer,128,&gotten) && gotten==11 && buffer[10]==55);
    cfg.size=65539;cfg.modified=131000000010000000;
    CHECK(!db_update(session,file.ref,&cfg,&found) && found.length==cfg.size && found.modified==cfg.modified);
    CHECK(!db_set_property(session,file.ref,"org.test.value",payload.data(),7,1));
    auto property=[](void*,const char* name,const uint8_t* data,size_t n){
        CHECK(std::string(name)=="org.test.value" && same(View(data,n),Bytes(7,37)));return 0;
    };
    CHECK(!db_properties(session,file.ref,nullptr,nullptr,property));
    CHECK(!db_rename(session,sub.ref,"Camera.MOV",file.ref,sub.ref,"photo.mp4",0));
    std::set<std::string> names;
    auto collect=[](void* ctx,const char* name,const DBEntry* meta,uint64_t next){
        CHECK(meta && meta->ref && next);
        static_cast<std::set<std::string>*>(ctx)->insert(name);return 0;
    };
    CHECK(!db_list(session,sub.ref,0,1,1,&names,collect));
    CHECK(names.size()==3 && names.contains("photo.mp4") && names.contains(".") && names.contains(".."));
    CHECK(!db_sync(session) && !db_finish(session));
#ifdef DISKBRIDGE_QUEUE_TRIAL
    CHECK(db_trial_queue(session,6,1<<20)==EIO);
#endif
    db_drop(session);
    CHECK(!db_mount(&io,digest,tmp.folder.c_str(),2,&session));
    CHECK(!db_lookup(session,sub.ref,"photo.mp4",&found,actual,sizeof(actual)) && found.length==cfg.size);
    CHECK(!db_read(session,file.ref,65530,buffer,128,&gotten) && gotten==9);
    CHECK(!db_remove(session,sub.ref,"photo.mp4",file.ref));
    CHECK(db_stat(session,file.ref,&found)==ESTALE);
    CHECK(!db_remove(session,state.root,"资料",sub.ref));
    CHECK(!db_finish(session));db_drop(session);
    Inspector confirmed(device.disk);audit(confirmed);
    std::cout<<"C boundary, opt-in, lazy writer, transactions, enumeration, attributes, remount OK\n";
}
