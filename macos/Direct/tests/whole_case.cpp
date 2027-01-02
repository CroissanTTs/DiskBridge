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
template<class Body> void refuses(u32 code,Body test){
    try{test();}catch(Fault f){CHECK(f.code==code);return;}
    CHECK(false);
}
// Preview saves into a temporary file, then echoes st_mode before replacement.
// These checks run on both sector sizes, against the public transport.
void previewModeEcho(Server& host,u64 file,u64 directory){
    auto setMode=[&](u64 ref,u32 mode,bool owner=false,bool group=false,bool stale=false){
        auto arg=handle(host,ref);
        arg.i(1,mode);
        arg.i(owner);
        if(owner)arg.i(getuid()+1);
        arg.i(group);
        if(group)arg.i(getgid()+1);
        arg.i(0,0,0,stale); // No size or timestamps, optional ctime guard.
        if(stale)arg.i(0,0);
        return request(host,arg,2);
    };
    auto fileReply=setMode(file,0100600);
    In f{fileReply.b};
    CHECK(f.i()==0 && f.i()==0 && f.i()==1 && f.i()==1 && f.i()==0600);
    auto dirReply=setMode(directory,0040700);
    In d{dirReply.b};
    CHECK(d.i()==0 && d.i()==0 && d.i()==1 && d.i()==2 && d.i()==0700);
    setMode(file,0600);
    for(u32 bad:{0040700u,0100644u,0104600u,0102600u,0101600u,0120600u,0x80000180u})
        refuses(1,[&]{setMode(file,bad);});
    refuses(1,[&]{setMode(directory,0100600);});
    refuses(1,[&]{setMode(file,0100600,true);});
    refuses(1,[&]{setMode(file,0100600,false,true);});
    refuses(10002,[&]{setMode(file,0100600,false,false,true);});
    auto arg=handle(host,directory);
    name(arg,"invalid-typed-mode");
    arg.i(1,1,0100600,0,0,0,0,0); // GUARDED CREATE with a typed mode.
    refuses(1,[&]{request(host,arg,8);});
    refuses(2,[&]{host.lookup(directory,"invalid-typed-mode");});
}
void windowsFolders(Server& host,bool reopen){
    const auto root=host.root;
    constexpr auto system="System Volume Information", bin="$RECYCLE.BIN";
    constexpr auto side="._System Volume Information";
    auto project=host.lookup(root,"工程").ref;
    if(!reopen){
        const DBUpdates hidden{UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,1};
        DBEntry e{};
        CHECK(!db_create(host.v,root,system,1,&hidden,&e));
        CHECK(!db_create(host.v,project,system,1,&hidden,&e));
        CHECK(!db_create(host.v,root,"Personal",1,&hidden,&e));
        create(host,root,bin,true); // a visible directory with a system-like name
        put(host,create(host,root,"._RECYCLER",false),0,Bytes{1,2,3});
        CHECK(!db_create(host.v,root,"RECYCLER",1,&hidden,&e));
        CHECK(!db_create(host.v,root,"RECYCLED",0,&hidden,&e));
    }
    auto folder=host.lookup(root,system);
    CHECK(folder.directory && (folder.flags&2));
    auto lookup=[&](u64 dir,const char *label){
        auto arg=handle(host,dir);
        name(arg,label);
        return request(host,arg,3);
    };
    refuses(2,[&]{lookup(project,side);});
    refuses(2,[&]{lookup(root,"._$RECYCLE.BIN");});
    refuses(2,[&]{lookup(root,"._Personal");});
    refuses(2,[&]{lookup(root,"._RECYCLED");});
    expect(host,host.lookup(root,"._RECYCLER").ref,{1,2,3});
    DBEntry entry{};
    char actual[128]{};
    CHECK(db_lookup(host.v,root,side,&entry,actual,sizeof actual)==ENOENT);
    // Finder must see kIsInvisible while clients enumerating names still
    // see the original folder. Nothing extra should exist on the NTFS disk.
    auto reply=lookup(root,side);
    In result{reply.b};
    CHECK(!result.i());
    auto id=host.get(result);
    CHECK(id!=folder.ref && id!=root);
    CHECK(db_stat(host.v,id,&entry)==EPERM);
    CHECK(host.lookup(root,"._system volume information").ref==id);
    refuses(2,[&]{lookup(root,"._System Volume Information backup");});
    CHECK(result.i()==1 && result.i()==1 && result.i()==0400);
    auto access=handle(host,id);
    access.i(0x3f);
    auto permissions=request(host,access,4);
    In allowed{View(permissions.b).last(4)};
    CHECK(allowed.i()==1);
    auto read=handle(host,id);
    read.q(0);
    read.i(4096);
    auto data=request(host,read,6);
    In payload{data.b};
    CHECK(!payload.i() && payload.i()==1);
    payload.take(84);
    auto length=payload.i();
    CHECK(length>=82 && payload.i()==1);
    auto bytes=payload.opaque(4096);
    CHECK(bytes.size()==length && bytes[58]==0x40 && !bytes[59]);
    In header{bytes};
    CHECK(header.i()==0x00051607 && header.i()==0x00020000);
    auto slice=handle(host,id);
    slice.q(58);
    slice.i(1);
    auto one=request(host,slice,6);
    CHECK(one.b.at(one.b.size()-4)==0x40);
    refuses(30,[&]{put(host,id,0,Bytes{0});});
    refuses(30,[&]{create(host,root,side,false);});
    u64 systemCookie=0;
    for(bool plus:{false,true}){
        Out listing;
        CHECK(host.iter(listing,root,0,plus,32768));
        In entries{listing.b};
        bool found=false,info=false,realSidecar=false;
        u64 lastPhysical=0,metadataCookie=0;
        while(!entries.b.empty()){
            CHECK(entries.i()==1);
            auto file=entries.q();
            auto label=entries.name(true);
            if(label==side){CHECK(!info && file==id);info=true;}
            if(label=="._RECYCLER"){CHECK(!realSidecar);realSidecar=true;}
            if(label==system){CHECK(file==folder.ref);found=true;}
            auto cookie=entries.q();
            if(info)metadataCookie=cookie;else lastPhysical=cookie;
            if(plus){
                CHECK(entries.i()==1);
                entries.take(84);
                CHECK(entries.i()==1 && host.get(entries)==file);
            }
        }
        CHECK(found && info && realSidecar && lastPhysical && metadataCookie>lastPhysical);
        CHECK(!systemCookie || systemCookie==metadataCookie);
        systemCookie=metadataCookie;
        Out tail,done;
        CHECK(host.iter(tail,root,lastPhysical,plus,320));
        In item{tail.b};
        CHECK(item.i()==1 && item.q()==id && item.name()==side && item.q()==metadataCookie);
        CHECK(host.iter(done,root,metadataCookie,plus,320) && done.b.empty());
    }
    CHECK(db_lookup(host.v,root,side,&entry,actual,sizeof actual)==ENOENT);
    auto unlink=handle(host,root);
    name(unlink,side);
    refuses(30,[&]{request(host,unlink,12);});
    auto move=handle(host,root);
    name(move,"Personal");
    host.handle(move,root);
    name(move,side);
    refuses(30,[&]{request(host,move,14);});
    CHECK(host.lookup(root,"Personal").directory);
    if(!reopen){
        // A second virtual entry must survive a page boundary. Clearing
        // Hidden must immediately retire its handle but leave the folder.
        DBUpdates toggle{UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,UINT64_MAX,1};
        const auto recycle=host.lookup(root,bin).ref;
        CHECK(!db_update(host.v,recycle,&toggle,&entry) && (entry.flags&2));
        const auto second=host.lookup(root,"._$recycle.bin").ref;
        CHECK(second!=id && second!=recycle);
        for(bool plus:{false,true}){
            Out part;
            CHECK(host.iter(part,root,systemCookie,plus,320));
            In item{part.b};
            CHECK(item.i()==1 && item.q()==second && item.name()=="._$RECYCLE.BIN");
            auto last=item.q();
            CHECK(last>systemCookie);
            Out done;
            CHECK(host.iter(done,root,last,plus,320) && done.b.empty());
        }
        toggle.hidden=2;
        CHECK(!db_update(host.v,recycle,&toggle,&entry) && !(entry.flags&2));
        refuses(2,[&]{lookup(root,"._$RECYCLE.BIN");});
        refuses(70,[&]{host.stat(second);});
        CHECK(host.lookup(root,bin).ref==recycle && host.stat(id).length==length);
    }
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
    const auto sidecar=host.lookup(root,"._existing.bin");
    Bytes original(65539,key),patch(8195,u8(key+1)),draft(40973,u8(key+2));
    if(!reopen){
        CHECK(sidecar.length==4096 && !(sidecar.flags&6));
        put(host,sidecar.ref,84,Bytes{'A','T','T','R'});
        expect(host,old.ref,original);
        put(host,old.ref,4093,patch);
        CHECK(host.lookup(root,"existing.bin").ref==old.ref);
        auto project=create(host,root,"工程",true);
        auto folder=create(host,project,"文档",true);
        auto result=create(host,folder,"report.docx",false);
        put(host,result,0,Bytes(1234,0));
        auto temp=create(host,root,"draft.tmp",false);
        put(host,temp,0,draft);
        previewModeEcho(host,temp,folder);
        expect(host,temp,draft);
        auto move=handle(host,root);
        name(move,"draft.tmp");
        host.handle(move,folder);
        name(move,"report.docx");
        request(host,move,14);
        CHECK(host.lookup(folder,"report.docx").ref==temp);
        for(const char* metadata:{".DS_Store","._.DS_Store"}){
            put(host,create(host,root,metadata,false),0,Bytes{key,1});
            auto stage=create(host,folder,"store.tmp",false);
            put(host,stage,0,Bytes{key,2});
            auto publish=handle(host,folder);
            name(publish,"store.tmp");
            host.handle(publish,folder);
            name(publish,metadata);
            request(host,publish,14);
        }
        put(host,create(host,folder,"._report.docx",false),0,Bytes{key,3});
        create(host,root,"discard",false);
        auto remove=handle(host,root);
        name(remove,"discard");
        request(host,remove,12);
    }
    std::copy(patch.begin(),patch.end(),original.begin()+4093);
    expect(host,old.ref,original);
    CHECK((host.lookup(root,"._existing.bin").flags&6)==6);
    CHECK(!(host.lookup(root,"existing.bin").flags&6));
    auto project=host.lookup(root,"工程").ref;
    auto folder=host.lookup(project,"文档").ref;
    CHECK(host.lookup(project,"..").ref==root && host.lookup(folder,"..").ref==project);
    expect(host,host.lookup(folder,"report.docx").ref,draft);
    for(const char* metadata:{".DS_Store","._.DS_Store"}){
        // Exact reserved names retain legacy hidden-only behavior for short data.
        CHECK((host.lookup(root,metadata).flags&6)==2);
        CHECK((host.lookup(folder,metadata).flags&6)==2);
    }
    CHECK(!(host.lookup(folder,"._report.docx").flags&6));
    windowsFolders(host,reopen);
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
