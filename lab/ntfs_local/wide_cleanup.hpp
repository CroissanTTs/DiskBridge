// SPDX-License-Identifier: MIT
// Optional second-session cleanup, not part of the installed software.
// A plan contains only a run UUID, numeric file coordinates and digests from
// an independent NTFS reader. Never accept a relative path from the plan.
#pragma once
#include "wide_io.hpp"
#include <sstream>
namespace dbbench {
constexpr U recordMask=0x0000ffffffffffffULL;
inline bool validRun(const std::string& name) {
    if(!name.starts_with("Run-") || name.size()!=40 || name[18]!='4')return false;
    uuid_t raw;
    uuid_string_t canonical;
    if(uuid_parse(name.c_str()+4,raw))return false;
    uuid_unparse_lower(raw,canonical);
    return name.substr(4)==canonical;
}
struct Retained {
    Sample sample;
    U record;
    std::string proof;
    timespec changed{},modified{};
    void unchanged(const Folder& dir)const{
        dir.checkFile(sample);
        struct stat st{};
        io(!fstatat(dir.f.fd,sample.name.c_str(),&st,AT_SYMLINK_NOFOLLOW),"sample timestamp");
        auto same=[](timespec a,timespec b){return a.tv_sec==b.tv_sec && a.tv_nsec==b.tv_nsec;};
        need(st.st_ino==sample.inode && same(st.st_ctimespec,changed) && same(st.st_mtimespec,modified),
             "changed after verification");
    }
    void verify(const Folder& dir,const std::function<void(U)>& progress){
        File f=dir.openFile(sample.name,false,false);
        sample.inode=f.identity(dir.dev,sample.length);
        need((sample.inode&recordMask)==record,"NTFS record mismatch");
        struct stat st{};
        io(!fstat(f.fd,&st),"sample metadata");
        changed=st.st_ctimespec;modified=st.st_mtimespec;
        io(!fcntl(f.fd,F_NOCACHE,1),"no cache");
        std::vector<uint8_t> bytes(std::min(sample.length,block));
        sample.hashes.clear();
        for(U offset=0;offset<sample.length;offset+=block){
            auto n=std::min(block,sample.length-offset);
            auto rc=pread(f.fd,bytes.data(),n,off_t(offset));
            io(rc>=0,"recheck");
            need(rc==ssize_t(n),"short recheck");
            sample.hashes.push_back(sha(bytes.data(),n));
            progress(n);
        }
        need(proof==hex(sample.proof()),"retained file digest mismatch");
        sample.hashes.clear();
        sample.hashes.shrink_to_fit();
        need(f.identity(dir.dev,sample.length)==sample.inode,"lost sample");
        f.finish();
        unchanged(dir);
    }
};
struct Cleanup {
    std::string name;
    std::map<std::string,std::vector<Retained>> cases;
    explicit Cleanup(const std::string& text){
        need(text.size()>=41 && text.size()<65536,"invalid cleanup plan");
        std::istringstream input(text);
        std::getline(input,name);
        need(validRun(name),"unknown run");
        auto project=layout(64*GiB,true);
        auto large=layout(64*GiB,false);
        std::set<U> seen;
        std::string line;
        while(std::getline(input,line)){
            U kind=0,i=0,length=0,record=0;
            std::string hex,extra;
            std::istringstream row(line);
            need(bool(row>>kind>>i>>length>>record>>hex) && !(row>>extra) && (kind==1 || kind==2),
                 "invalid cleanup row");
            auto& samples=kind==1?large:project;
            auto& series=cases[kind==1?"large":"engineering"];
            need(i==series.size()+1 && i<=samples.size() && record>=32 && record<=recordMask &&
                 seen.insert(record).second && hex.size()==64 &&
                 hex.find_first_not_of("0123456789abcdef")==hex.npos,"invalid sample");
            Sample sample=samples[i-1];
            need(length && length<=sample.length+913,"invalid recorded length");
            sample.length=length;
            series.push_back({std::move(sample),record,hex});
        }
        need(input.eof() && !cases.empty(),"empty cleanup");
    }

    void run(const Folder& root,const std::function<void()>& guard,const std::function<void(U)>& note){
        guard();
        auto work=root.sub(name);
        std::map<std::string,Folder> dirs;
        std::map<std::pair<std::string,std::string>,Folder> groups;
        for(auto& [stage,series]:cases){
            const auto& dir=dirs.emplace(stage,work.sub(stage)).first->second;
            for(auto& item:series){
                auto id=std::pair{stage,item.sample.group};
                if(!groups.contains(id))groups.emplace(id,dir.sub(item.sample.group));
                item.verify(groups.at(id),note);
            }
        }
        // A changed or missing entry aborts before any unlink in this run.
        auto check=[&](const std::string& stage,const Retained& item)->const Folder&{
            const auto& dir=dirs.at(stage);
            const auto& sub=groups.at({stage,item.sample.group});
            need(root.sub(name).id==work.id && work.sub(stage).id==dir.id &&
                 dir.sub(item.sample.group).id==sub.id,"sample directory replaced");
            item.unchanged(sub);
            return sub;
        };
        guard();
        for(auto& [stage,series]:cases)for(auto& item:series)check(stage,item);
        guard();
        for(auto& [stage,series]:cases){
            const auto& dir=dirs.at(stage);
            for(auto& item:series){
                const auto& sub=check(stage,item);
                io(!unlinkat(sub.f.fd,item.sample.name.c_str(),0),"unlink checked sample");
            }
            for(auto& [key,sub]:groups)if(key.first==stage){
                need(dir.sub(key.second).id==sub.id,"replaced group");
                sub.f.finish();
                io(!unlinkat(dir.f.fd,key.second.c_str(),AT_REMOVEDIR),"remove empty group");
            }
            need(work.sub(stage).id==dir.id,"replaced case");
            dirs.at(stage).f.finish();
            io(!unlinkat(work.f.fd,stage.c_str(),AT_REMOVEDIR),"remove empty case");
        }
        need(root.sub(name).id==work.id,"replaced run");
        work.f.finish();
        io(!unlinkat(root.f.fd,name.c_str(),AT_REMOVEDIR),"remove empty run");
        guard();
    }
};
}
