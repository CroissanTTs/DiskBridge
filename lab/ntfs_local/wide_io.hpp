// SPDX-License-Identifier: MIT
#pragma once
#include "wide.hpp"
#include <map>
#include <set>
#include <uuid/uuid.h>

namespace dbbench {
struct File {
    int fd;
    explicit File(int value):fd(value){io(fd>=0,"open");}
    File(const File&)=delete;
    File(File&& v)noexcept:fd(v.fd){v.fd=-1;}
    ~File(){if(fd>=0)close(fd);}
    void finish(){int r=close(fd);fd=-1;io(!r,"close");}
    void sync()const{
        io(!fsync(fd),"fsync");
        io(!fcntl(fd,F_FULLFSYNC,1),"full sync");
    }
    U identity(dev_t device,U length)const{
        struct stat s{};
        io(!fstat(fd,&s),"fstat");
        need(s.st_dev==device && s.st_uid==getuid() && S_ISREG(s.st_mode) && s.st_nlink==1 &&
             s.st_size>=0 && U(s.st_size)==length && s.st_ino,"file changed");
        return s.st_ino;
    }
};
struct Folder {
    File f;
    U id;
    dev_t dev;
    explicit Folder(int fd):f(fd){
        struct stat st{};
        io(!fstat(f.fd,&st),"directory");
        need(S_ISDIR(st.st_mode) && st.st_uid==getuid(),"unowned test directory");
        id=st.st_ino;dev=st.st_dev;
    }
    static void name(const std::string& value){
        need(!value.empty() && value!="." && value!=".." && value.find('/')==std::string::npos &&
             value.find('\0')==std::string::npos,"invalid test name");
    }
    Folder sub(const std::string& value,bool create=false)const{
        name(value);
        if(create)io(!mkdirat(f.fd,value.c_str(),0700),"make directory");
        Folder out(openat(f.fd,value.c_str(),O_NOFOLLOW|O_CLOEXEC|O_DIRECTORY|O_RDONLY));
        need(out.dev==dev && out.id!=id,"test directory changed");
        return out;
    }
    File openFile(const std::string& value,bool write,bool create)const{
        name(value);
        return File(openat(f.fd,value.c_str(),O_CLOEXEC|O_NOFOLLOW|(write?O_RDWR:O_RDONLY)|
                           (create?O_CREAT|O_EXCL:0),0600));
    }
    void checkFile(const Sample& s)const{
        struct stat st{};
        io(!fstatat(f.fd,s.name.c_str(),&st,AT_SYMLINK_NOFOLLOW),"lookup sample");
        need(st.st_dev==dev && st.st_ino==s.inode && st.st_uid==getuid() && S_ISREG(st.st_mode) &&
             st.st_nlink==1 && U(st.st_size)==s.length,"test file replaced");
    }
};
struct Measurement {
    U bytes=0,ioNs=0,wallNs=0,worst=0,files=0,syncNs=0;
    U sliceStart=0,sliceBytes=0;
    std::vector<std::pair<U,U>> slices;
    void add(U count,U elapsed){
        bytes+=count;ioNs+=elapsed;worst=std::max(worst,elapsed);
        sliceBytes+=count;
        if(sliceBytes>=4*GiB)split();
    }
    void split(){
        if(!sliceBytes)return;
        U t=now();slices.push_back({sliceBytes,t-sliceStart});
        sliceStart=t;sliceBytes=0;
    }
    void sync(const File& f){
        auto t=now();f.sync();auto n=now()-t;
        ioNs+=n;syncNs+=n;
    }
    void close(File& f){
        auto t=now();f.finish();ioNs+=now()-t;
    }
};
inline std::string uuid(){
    uuid_t b;
    uuid_string_t name;
    uuid_generate_random(b);
    uuid_unparse_lower(b,name);
    return name;
}
class Bench {
    std::array<Slot,3> slots{};
    using Folders=std::map<std::string,Folder>;
    std::function<void(const std::string&)> log;
    std::function<void()> guard;
    unsigned seed;
    static void cache(const File& f){io(fcntl(f.fd,F_NOCACHE,1)==0,"F_NOCACHE");}
    void transfer(const Folder& dir,Sample& s,Measurement& r,bool writing,bool create,unsigned pass) {
        File f=dir.openFile(s.name,writing,create);
        auto fileID=f.identity(dir.dev,create?0:s.length);
        if(create){
            need(!s.inode,"duplicate create");
            s.inode=fileID;
        }else need(s.inode && s.inode==fileID,"changed inode");
        cache(f);
        auto count=parts(s.length);
        auto start=[&](U i){
            const auto at=i*block;
            slots[i%slots.size()].prepare(s.id,pass,at,std::min(block,s.length-at));
        };
        if(writing){
            s.hashes.resize(count);
            for(U i=0;i<std::min<U>(count,slots.size());++i)start(i);
        }else need(s.hashes.size()==count,"unrecorded file");
        for(U i=0;i<count;++i){
            auto& slot=slots[i%slots.size()];
            const auto at=i*block,n=std::min(block,s.length-at);
            slot.wait();
            if(writing)s.hashes[i]=slot.hash;
            U tick=now();
            auto rc=writing?pwrite(f.fd,slot.data(),n,off_t(at)):pread(f.fd,slot.data(),n,off_t(at));
            auto elapsed=now()-tick;
            io(rc>=0,writing?"write data":"read data");
            need(rc==ssize_t(n),"short I/O");
            r.add(n,elapsed);
            if((i+1)*block% (4*GiB)==0 && count>1024) {
                log("{\"progress\":"+std::to_string((i+1)*block)+",\"bytes\":"+std::to_string(s.length)+"}");
            }
            if(writing){
                if(i+slots.size()<count)start(i+slots.size());
            } else slot.compare(s.hashes[i],n);
        }
        if(writing){
            r.sync(f);
            s.version=pass;
        }else for(auto& slot:slots)slot.wait();
        need(f.identity(dir.dev,s.length)==s.inode,"end identity");
        r.close(f);
        dir.checkFile(s);
        ++r.files;
    }
    void replace(const Folder& dir,Sample& s,Measurement& r,unsigned pass) {
        dir.checkFile(s);
        Sample draft{s.group,"draft-"+uuid()+".tmp",s.id,s.length+(s.id%2?913:41)};
        if(!(s.id%2) && s.length>1024)draft.length=s.length-509;
        transfer(dir,draft,r,true,true,pass);
        dir.checkFile(s);
        need(draft.inode!=s.inode,"same draft");
        U time=now();
        io(!renameat(dir.f.fd,draft.name.c_str(),dir.f.fd,s.name.c_str()),"atomic replacement");
        r.ioNs+=now()-time;
        draft.name=s.name;
        dir.checkFile(draft);
        s=std::move(draft);
    }
    void patch(const Folder& dir,Sample& s,Measurement& r,unsigned pass) {
        File f=dir.openFile(s.name,true,false);
        need(f.identity(dir.dev,s.length)==s.inode,"patch inode");
        cache(f);
        U index=(parts(s.length)-1)/2;
        if(s.length>4*GiB+block)index=4*GiB/block;
        U at=index*block;
        U n=std::min(block,s.length-at);
        U offset=std::min<U>(8191,n/5);
        U len=std::min<U>(65539,n-offset);
        auto& old=slots[0];
        auto& edit=slots[1];
        old.prepare(s.id,s.version,at,n);
        edit.prepare(s.id,pass,at,n);
        old.wait();edit.wait();
        need(old.hash==s.hashes.at(index),"old revision");
        memcpy(old.data()+offset,edit.data()+offset,len);
        s.hashes[index]=sha(old.data(),n);
        auto tick=now();
        auto result=pwrite(f.fd,edit.data()+offset,len,off_t(at+offset));
        auto delay=now()-tick;
        io(result>=0,"partial overwrite");
        need(result==ssize_t(len),"short partial overwrite");
        r.add(len,delay);r.sync(f);
        need(f.identity(dir.dev,s.length)==s.inode,"size changed");
        r.close(f);dir.checkFile(s);++r.files;
    }
    void record(const std::string& task,U bytes,const char* label,unsigned pass,Measurement& r) {
        auto n=[](U v){return std::to_string(v);};
        std::string data="{\"workload\":\""+task+"\",\"set_bytes\":"+n(bytes)+
            ",\"operation\":\""+label+"\",\"version\":"+n(pass)+",\"bytes\":"+n(r.bytes)+
            ",\"files\":"+n(r.files)+",\"io_ns\":"+n(r.ioNs)+",\"wall_ns\":"+n(r.wallNs)+
            ",\"sync_ns\":"+n(r.syncNs)+",\"max_io_ns\":"+n(r.worst)+",\"slices\":[";
        for(size_t i=0;i<r.slices.size();++i){
            auto [size,duration]=r.slices[i];
            if(i)data+=",";
            data+="["+n(size)+","+n(duration)+"]";
        }
        log(data+"]}");
    }
public:
    Bench(std::function<void(const std::string&)> report,std::function<void()> gate,unsigned basis)
        :log(std::move(report)),guard(std::move(gate)),seed(basis){}
    std::vector<Sample> exercise(const Folder& work,U total,bool project,unsigned times=1,bool incremental=false){
        guard();
        need(times>=1 && times<=3 && seed<UINT32_MAX-20,"bad profile");
        std::string profile=project?"project":"single";
        auto samples=layout(total,project);
        Folders dirs;
        auto measure=[&](const char* title,unsigned pass,auto action){
            guard();
            log("{\"start\":\""+std::string(title)+"\",\"workload\":\""+profile+"\",\"set_bytes\":"+std::to_string(total)+"}");
            Measurement metric;
            U t=now();
            metric.sliceStart=t;
            for(auto& sample:samples){
                auto it=dirs.find(sample.group);
                if(it==dirs.end())it=dirs.emplace(sample.group,work.sub(sample.group,true)).first;
                action(it->second,sample,metric);
            }
            metric.wallNs=now()-t;
            metric.split();
            guard();
            need(metric.files && metric.bytes && metric.wallNs && metric.ioNs,"empty measurement");
            record(profile,total,title,pass,metric);
        };
        auto read=[&](const Folder& folder,Sample& s,Measurement& stats){
            transfer(folder,s,stats,false,false,0);
        };
        for(unsigned v=0;v<=times;++v){
            measure(v?"overwrite":"create",v,[&](const Folder& d,Sample& s,Measurement& stats){
                transfer(d,s,stats,true,v==0,seed+v);
            });
            measure(v?"read_after_overwrite":"read",v,read);
        }
        if(incremental){
            if(project){
                measure("atomic_save",times+1,[&](const Folder& d,Sample& s,Measurement& stats){
                    if(s.id%3==0 && s.length<4*MiB)replace(d,s,stats,seed+times+1);
                });
            }
            measure("in_place_edit",times+2,[&](const Folder& d,Sample& s,Measurement& stats){
                if(!project || s.id%3 || s.length>=4*MiB)patch(d,s,stats,seed+times+2);
            });
            measure("read_after_edit",times+2,read);
        }
        for(auto& s:samples){
            auto digest=hex(s.proof());
            log("{\"proof\":\""+digest+"\",\"file\":"+std::to_string(s.id)+
                ",\"length\":"+std::to_string(s.length)+",\"inode\":"+std::to_string(s.inode)+"}");
        }
        return samples;
    }
    // Called only on the fresh output of this run. Never recurse or remove
    // unknown entries. A substituted file stops cleanup before the first unlink.
    static void release(const Folder& work,const std::vector<Sample>& samples){
        Folders dirs;
        for(const auto& s:samples){
            if(!dirs.contains(s.group))dirs.emplace(s.group,work.sub(s.group));
            dirs.at(s.group).checkFile(s);
        }
        for(const auto& s:samples){
            auto& dir=dirs.at(s.group);
            dir.checkFile(s);
            io(!unlinkat(dir.f.fd,s.name.c_str(),0),"release sample");
        }
        for(const auto& [name,dir]:dirs){
            need(work.sub(name).id==dir.id,"directory changed");
            io(!unlinkat(work.f.fd,name.c_str(),AT_REMOVEDIR),"release sample folder");
        }
    }
};
}
