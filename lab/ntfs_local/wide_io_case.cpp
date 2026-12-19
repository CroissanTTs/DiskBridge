// SPDX-License-Identifier: MIT
// Small correctness fixture. The caller must supply a new, empty directory
// under a temporary APFS test mount. These are never published as SSD rates.
#include "wide_cleanup.hpp"
#include "check.hpp"
#include <filesystem>
#include <iostream>
using namespace dbbench;
int main(int argc,char** argv)try{
    CHECK(getuid() && argc==2);
    std::filesystem::path p=argv[1];
    CHECK(p.is_absolute() && std::filesystem::canonical(p)==p && std::filesystem::is_empty(p));
    CHECK(p.string().starts_with("/private/tmp/") && p.filename().string().starts_with("trial-"));
    Folder root(open(argv[1],O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_RDONLY));
    struct statfs st{};
    CHECK(!fstatfs(root.f.fd,&st) && std::string(st.f_fstypename)=="apfs" && st.f_flags&MNT_LOCAL);
    CHECK(p.string().starts_with(std::string(st.f_mntonname)+"/Temp/trial-"));
    unsigned calls=0;
    Bench bench([](const std::string& row){std::cout<<row<<"\n";},[&](){
        CHECK(std::filesystem::canonical(p)==p);
        ++calls;
    },721);
    for(bool project:{false,true}){
        auto files=bench.exercise(root,64*MiB,project,1,true);
        CHECK(files.size()==(project?94:1));
        auto copy=files;
        ++copy.back().inode;
        try{Bench::release(root,copy);CHECK(false);}catch(const std::runtime_error&){}
        auto check=[&](const Sample& s,const std::string& digest) {
            Retained item{s,s.inode & recordMask,digest};
            item.sample.inode=0;
            auto sub=root.sub(s.group);
            item.verify(sub,[](U){});
            CHECK(item.sample.inode==s.inode);
            item.unchanged(sub);
        };
        check(files.back(),hex(files.back().proof()));
        try{check(files.back(),std::string(64,'0'));CHECK(false);}catch(const std::runtime_error&){}
        try{check(copy.back(),hex(copy.back().proof()));CHECK(false);}catch(const std::runtime_error&){}
        auto record=uuid();
        CHECK(validRun("Run-"+record));
        CHECK(!validRun("Run-../"+record) && !validRun("/Volumes/Data"));
        Bench::release(root,files);
        CHECK(std::filesystem::is_empty(p));
    }
    CHECK(calls==28);
    std::string run="Run-"+uuid();
    std::string plan=run+"\n";
    {
        auto test=root.sub(run,true);
        for(U kind:{1,2}){
            auto s=layout(64*GiB,kind==2).front();
            auto folder=test.sub(kind==1?"large":"engineering",true).sub(s.group,true);
            auto file=folder.openFile(s.name,true,true);
            std::vector<uint8_t> v(kind==1?3*block+111:s.length);
            arc4random_buf(v.data(),v.size());
            CHECK(write(file.fd,v.data(),v.size())==ssize_t(v.size()));
            s.inode=file.identity(root.dev,v.size());
            s.length=v.size();
            for(U i=0;i<v.size();i+=block)s.hashes.push_back(sha(v.data()+i,std::min<U>(block,v.size()-i)));
            plan+=std::to_string(kind)+" 1 "+std::to_string(s.length)+" "+
                  std::to_string(s.inode&recordMask)+" "+hex(s.proof())+"\n";
        }
    }
    auto bad=plan;
    auto& letter=bad[bad.size()-2];
    letter=letter=='0'?'1':'0';
    try{Cleanup(bad).run(root,[]{},[](U){});CHECK(false);}catch(const std::runtime_error&){}
    try{Cleanup invalid(plan+"../discard\n");CHECK(false);}catch(const std::runtime_error&){}
    U total=0;
    Cleanup(plan).run(root,[]{},[&](U n){total+=n;});
    CHECK(total==3*block+111+1253 && std::filesystem::is_empty(p));
    std::cerr<<"PASS bounded new, overwrite, read, atomic, patch, exact digest, no substituted cleanup\n";
}catch(const std::exception& x){std::cerr<<x.what()<<"\n";return 1;}
