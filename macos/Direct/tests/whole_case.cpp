// SPDX-License-Identifier: MIT
// Test the public export without mounting or opening any device. The Python
// harness creates two private, disposable images with the same Unicode label.
#include "check.hpp"
#include "KernelMount.hpp"

#if defined(DISKBRIDGE_DIRECT_TRIAL) || defined(DISKBRIDGE_IMAGE_LAB)
#error This test must use the whole-volume transport.
#endif

namespace {
using namespace direct;
void name(Out& out,std::string_view text){
    out.blob(View(reinterpret_cast<const u8*>(text.data()),text.size()));
}
struct Image {
    OwnedFD file;
    Disc disk;
    Proof proof;
    Volume volume{nullptr,db_drop};
    LocalExport local;

    static int openFixture(const char* path,u64 bytes) {
        struct stat st{};
        CHECK(!lstat(path,&st) && S_ISREG(st.st_mode) && st.st_uid==getuid() &&
              st.st_nlink==1 && !(st.st_mode&0077) && st.st_size==off_t(bytes));
        int fd=open(path,O_RDWR|O_EXLOCK|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        struct stat live{};
        CHECK(fd>=0 && !fstat(fd,&live) && live.st_dev==st.st_dev && live.st_ino==st.st_ino &&
              live.st_size==st.st_size && live.st_nlink==1 && S_ISREG(live.st_mode));
        return fd;
    }
    Image(const char* path,u64 bytes,u32 sector,const std::string& journal)
        :file(openFixture(path,bytes)),disk(file.fd,bytes,sector),proof(probe(disk,journal)){
        CHECK(proof.label=="DB-整卷" && !proof.recover && !disk.touched);
        CHECK(probe(disk,journal)==proof && !disk.touched && !disk.failed);
        auto io=disk.callbacks(true);
        // Regular files use F_FULLFSYNC, unlike physical disk controllers.
        io.flush=[](void* p){
            auto& d=*static_cast<Disc*>(p);
            if(!d.admitted || d.failed || fcntl(d.fd,F_FULLFSYNC))return EIO;
            ++d.barriers;
            return 0;
        };
        disk.admitted=true;
        volume=openVolume(io,proof.token,journal.c_str());
        prepareExport(local,volume.get());
        CHECK(local.info.writable && !local.info.pending && !local.info.stopped);
    }
    void finish(){
        CHECK(!db_finish(local.v) && disk.touched && disk.barriers && !disk.failed);
    }
};

Out request(Server& host,Out arg,u32 op){
    In input{arg.b};
    Out reply;
    host.perform(input,reply,op);
    CHECK(!host.persist());
    return reply;
}
Out handle(Server& host,u64 ref){Out a;host.handle(a,ref);return a;}
u64 create(Server& host,u64 parent,const char *text,bool directory){
    auto arg=handle(host,parent);
    name(arg,text);
    if(!directory)arg.i(1);
    arg.i(0,0,0,0,0,0);
    auto reply=request(host,arg,directory?9:8);
    In out{reply.b};
    CHECK(!out.i() && out.i()==1);
    return host.get(out);
}
void put(Server& host,u64 ref,u64 pos,View data){
    auto arg=handle(host,ref);
    arg.q(pos);
    arg.i(static_cast<u32>(data.size()),2);
    arg.blob(data);
    auto result=request(host,arg,7);
    In last{View(result.b).last(16)};
    CHECK(last.i()==data.size() && last.i()==2);
}
void expect(Server& host,u64 ref,Bytes expected){
    auto arg=handle(host,ref);
    arg.q(0);
    arg.i(chunk);
    auto reply=request(host,arg,6);
    In content{reply.b};
    CHECK(!content.i() && content.i()==1);
    content.take(84);
    CHECK(content.i()==expected.size() && content.i()==1);
    auto data=content.opaque(chunk);
    CHECK(std::equal(data.begin(),data.end(),expected.begin(),expected.end()));
}
void rejectHandle(Server& server,Out arg){
    try { (void)request(server,arg,1); }
    catch(Fault f){CHECK(f.code==70);return;}
    CHECK(false);
}
// Exercise MOUNT v3 in memory. Only the current export can yield its root.
void checkMount(Server& host,std::string_view path,bool allowed){
    Out call;
    call.i(42,0,2,100005,3,1,0,0,0,0);
    name(call,path);
    auto reply=host.request(call.b);
    In result{reply};
    CHECK(result.i()==42 && result.i()==1);
    for(int i=0;i<4;i++)CHECK(result.i()==0);
    CHECK(result.i()==(allowed?0u:13u));
    if(allowed)CHECK(host.get(result)==host.root && result.i()==1 && result.i()==1);
    result.end();
}
void exercise(Server& host,u8 key,bool reopen){
    const u64 root=host.root;
    CHECK(root && root==host.volumeRoot && host.lookup(root,"..").ref==root);
    DBEntry reserved{};
    CHECK(db_stat(host.v,0,&reserved)==EPERM);
    const auto old=host.lookup(root,"EXISTING.BIN");
    Bytes original(65539,key),patch(8195,u8(key+1)),draft(40973,u8(key+2));
    if(!reopen){
        expect(host,old.ref,original);
        put(host,old.ref,4093,patch);
        CHECK(host.lookup(root,"existing.bin").ref==old.ref);
        auto project=create(host,root,"工程",true);
        auto folder=create(host,project,"文档",true);
        auto result=create(host,folder,"report.docx",false);
        put(host,result,0,Bytes(1234,0));
        auto temp=create(host,root,"draft.tmp",false);
        put(host,temp,0,draft);
        auto move=handle(host,root);
        name(move,"draft.tmp");
        host.handle(move,folder);
        name(move,"report.docx");
        request(host,move,14);
        CHECK(host.lookup(folder,"report.docx").ref==temp);
        create(host,root,"discard",false);
        auto remove=handle(host,root);
        name(remove,"discard");
        request(host,remove,12);
    }
    std::copy(patch.begin(),patch.end(),original.begin()+4093);
    expect(host,old.ref,original);
    auto project=host.lookup(root,"工程").ref;
    auto folder=host.lookup(project,"文档").ref;
    CHECK(host.lookup(project,"..").ref==root && host.lookup(folder,"..").ref==project);
    expect(host,host.lookup(folder,"report.docx").ref,draft);
    Out listing;
    CHECK(host.iter(listing,root,0,true,32768) && !listing.b.empty());
}
}
int main() try {
    CHECK(getuid() && getuid()==geteuid() && privateDirectory(".") && privateDirectory("state"));
    char path[PATH_MAX]{};
    CHECK(realpath("state",path));
    Out retired;
    std::string previous;
    for(bool reopen:{false,true}){
        Image first("first.img",128ull<<20,512,path),second("second.img",144ull<<20,4096,path);
        CHECK(first.proof.token!=second.proof.token);
        // Finder displays the final component, including the reserved collision suffix.
        KernelMount one(first.local,"/Volumes/DB-整卷",1,1),two(second.local,"/Volumes/DB-整卷 1",1,2);
        auto primary=first.local.exportName,other=second.local.exportName;
        CHECK(primary.starts_with("/DiskBridge-") && primary.ends_with("/DB-整卷"));
        CHECK(other.starts_with("/DiskBridge-") && other.ends_with("/DB-整卷 1"));
        Server a(first.local),b(second.local);
        checkMount(a,primary,true);
        checkMount(b,other,true);
        checkMount(a,other,false);
        checkMount(b,primary,false);
        checkMount(a,"/DB-整卷",false);
        if(reopen)checkMount(a,previous,false);
        previous=primary;
        if(reopen)rejectHandle(a,retired);
        retired=handle(a,a.root);
        rejectHandle(b,retired);
        exercise(a,17,reopen);
        exercise(b,83,reopen);
        if(!reopen){first.finish();second.finish();}
        else {
            CHECK(!first.disk.touched && !second.disk.touched);
            CHECK(!db_finish(a.v) && !db_finish(b.v));
        }
    }
    std::cout<<"PASS Finder names, session-specific mounts, two same-name volumes, root, cross-directory replace, isolation, reopen\n";
}catch(Fault f){std::cerr<<"export error "<<f.code<<'\n';return 1;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
