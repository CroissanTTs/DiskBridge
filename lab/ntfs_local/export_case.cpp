// SPDX-License-Identifier: MIT
// Offline NFS request tests over a read-only NTFS geometry. No socket or mount.
#include "local_export.hpp"
#include "check.hpp"

int main(int argc,char** argv) {
    CHECK(argc==2);
    int fd=open(argv[1], O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    struct stat s{};
    CHECK(fd>=0 && fstat(fd,&s)==0 && S_ISREG(s.st_mode) && s.st_size==(160ll<<30));
    DBDevice read{};
    read.context=&fd;
    read.capacity=s.st_size;
    read.sector=512;
    read.read=[](void* p,u64 off,u8* data,size_t n){
        return pread(*static_cast<int*>(p),data,n,off_t(off))==ssize_t(n)?0:EIO;
    };
    LocalExport view;
    char key[65]{},label[1024]{};
    CHECK(db_identify(&read,key,sizeof key,label,sizeof label)==0);
    CHECK(db_mount(&read,key,nullptr,2,&view.v)==0);
    CHECK(db_state(view.v,&view.info)==0 && !view.info.writable);
    Server host(view);
    Out root,info;
    host.handle(root,view.info.root);
    In input{root.b};
    host.perform(input,info,19);
    CHECK(info.b.size()>20);
    In tail{View(info.b).last(20)};
    auto maximum=tail.q();
    std::cout<<"FSINFO file bound = "<<maximum<<" bytes\n";
    bool ok=maximum>=64ull<<30 && maximum<=read.capacity;
    auto request=[&](u32 op,u64 pos){
        Out arg=root,reply;
        if(op==7){
            arg.q(pos);
            arg.i(1,2);
            arg.blob(std::array<u8,1>{1});
        }else{
            arg.i(0,0,0,1);arg.q(pos);arg.i(0,0,0);
        }
        In query{arg.b};
        try{host.perform(query,reply,op);}
        catch(Fault f){return f.code;}
        return u32(0);
    };
    // Reaching the read-only backend returns EROFS, not a wire-level EFBIG.
    for(u32 op:{2,7}){
        auto rc=request(op,(64ull<<30)-(op==7));
        std::cout<<"operation "<<op<<" at 64 GiB boundary returned "<<rc<<"\n";
        if(rc!=30)ok=false;
        CHECK(request(op,UINT64_MAX)==27);
    }
    size_t count=0;
    try {
        for(u64 i=100;i<100100;++i){
            Out encoded;
            host.handle(encoded,i);
            In p{encoded.b};
            CHECK(host.get(p)==i);
            ++count;
        }
    } catch(Fault f){
        std::cerr<<"handle failure after "<<count<<" files, error "<<f.code<<'\n';
        ok=false;
    }
    auto stale=[&](Server& server,Bytes h){
        try{In p{h};server.get(p);}
        catch(Fault f){return f.code==70;}
        return false;
    };
    Server reopened(view);
    CHECK(stale(reopened,root.b));
    auto bad=root.b;
    bad.back()^=1;
    CHECK(stale(host,bad));
    db_drop(view.v);
    close(fd);
    if(!ok)return 1;
    std::cout<<"PASS 64 GiB boundary, overflow, 100000 handles and stale or modified IDs\n";
}
