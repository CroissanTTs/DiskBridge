// SPDX-License-Identifier: MIT
#include "ledger.hpp"
#include "journal_limits.hpp"
#include "pool.hpp"
#include <CommonCrypto/CommonHMAC.h>
#include <cstdlib>
#include <cstdio>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace db {
namespace {
constexpr U64 frameLimit=journal_limits::maxFrame;
static_assert(sizeof(Digest)==32 && pageBytes==4096);
constexpr U64 rotationMinimum=64*1024*1024;
constexpr U64 proofBudget=64*1024*1024;
constexpr U64 rotationSpace=48*1024*1024;
constexpr U64 rotationMaximum=proofBudget+rotationSpace;
// Streaming copies can append one 32-byte receipt per 4 KiB. Keep the
// existing record format and full barriers. Grow only receipt-heavy sessions,
// and cap the active log even when a device never gets disconnected.

constexpr U64 framePages=81920;
constexpr U64 frameRanges=16384;
constexpr U64 verifiedPages=4*1024*1024;
// One last transaction can exceed the byte threshold. Its maximum number
// of distinct pages is the receipt count plus the metadata page count.
static_assert(rotationMaximum/sizeof(Digest)+framePages+16384<=verifiedPages);
struct Handle {
    int fd=-1;
    explicit Handle(int num=-1):fd(num){}
    ~Handle(){if(fd>=0)close(fd);}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    Handle(Handle&& from)noexcept:fd(std::exchange(from.fd,-1)){}
    Handle& operator=(Handle&& from) noexcept {
        if(fd>=0)close(fd);
        fd=std::exchange(from.fd,-1);return *this;
    }
    void persist() const {
        if(fcntl(fd,F_FULLFSYNC)<0)fail(errno,"cannot durably synchronize journal");
    }
    struct stat info(bool directory)const{
        struct stat st{};
        if(fstat(fd,&st)<0)fail(errno,"cannot identify journal object");
        check(st.st_uid==geteuid() && !(st.st_mode&077) &&
              (directory ? S_ISDIR(st.st_mode) : (S_ISREG(st.st_mode) && st.st_nlink==1)),
              EACCES,"private local journal required");
        return st;
    }
};
Handle openDirectory(int parent,const char* path,bool create) {
    if(create && mkdirat(parent,path,0700)<0 && errno!=EEXIST)fail(errno,"cannot create journal directory");
    Handle handle(openat(parent,path,O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
    if(handle.fd<0)fail(errno,"cannot open journal directory");
    handle.info(true);
    return handle;
}
Handle ordinary(int parent,const char* name,int mode) {
    Handle h(openat(parent,name,mode|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600));
    if(h.fd<0)fail(errno,"journal file unavailable");
    h.info(false);
    return h;
}
bool exists(int dir,const char* name) {
    struct stat st{};
    if(fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW)==0)return true;
    if(errno!=ENOENT)fail(errno,"cannot inspect recovery file");
    return false;
}
void removeFile(int dir,const char* name) {
    if(!exists(dir,name))return;
    (void)ordinary(dir,name,O_RDONLY);
    if(unlinkat(dir,name,0)<0)fail(errno,"cannot retire journal entry");
}
void publish(int dir,const char* from,const char* to) {
    if(renameatx_np(dir,from,dir,to,RENAME_EXCL)<0)fail(errno,"cannot publish recovery entry");
}
// Keep an open reference across both barriers. An unchanged directory
// and key do not establish that the same rollback file is still there.
struct Draft {
    Handle file{-1};
    struct stat written{};
    void verify(const Handle& dir,const char* name)const{
        const auto current=ordinary(dir.fd,name,O_RDONLY).info(false);
        check(written.st_dev==current.st_dev && written.st_ino==current.st_ino &&
              written.st_size==current.st_size && written.st_mtimespec.tv_sec==current.st_mtimespec.tv_sec &&
              written.st_mtimespec.tv_nsec==current.st_mtimespec.tv_nsec,
              EIO,"journal draft changed");
    }
};
// Write a private, authenticated file before atomically publishing it.
Draft writeDraft(const Handle& dir,const char* name,View bytes) {
    auto h=ordinary(dir.fd,name,O_WRONLY|O_CREAT|O_EXCL);
    while(!bytes.empty()){
        auto n=write(h.fd,bytes.data(),bytes.size());
        if(n<0 && errno==EINTR)continue;
        if(n<=0)fail(n?errno:EIO,"short journal write");
        bytes=bytes.subspan(U64(n));
    }
    h.persist();
    auto written=h.info(false);
    Draft draft{std::move(h),written};
    draft.verify(dir,name);
    return draft;
}
Draft saveIntent(const Handle& dir,const char* name,View bytes) {
    auto draft=writeDraft(dir,"building",bytes);
    publish(dir.fd,"building",name);
    dir.persist();
    return draft;
}

// "pending" contains rollback data only. If power is lost at this point,
// the new extents have no published references. They may all be absent.
// Recovery validates the previous generation through the before-images and
// never adopts a pending extent. Keep the file AND its directory durable,
// wait for the first device barrier, and join before any metadata write.
// The committed name is still published only after the second barrier.
Draft saveFrame(const Handle& dir,const char* name,View bytes,Media* device=nullptr) {
    if(!device)return saveIntent(dir,name,bytes);
    check(std::string_view(name)=="pending",EINVAL,"only rollback intent may overlap a device barrier");
    struct Job {
        const Handle& dir;
        View bytes;
        Draft draft;
        std::exception_ptr error;
    } job{dir,bytes,{},{}};
    auto group=dispatch_group_create();
    if(!group){device->sync();return saveIntent(dir,name,bytes);}
    dispatch_group_async_f(group,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),&job,
        [](void* context) noexcept {
            auto& task=*static_cast<Job*>(context);
            try{task.draft=saveIntent(task.dir,"pending",task.bytes);}
            catch(...){task.error=std::current_exception();}
        });
    std::exception_ptr failed;
    try{device->sync();}catch(...){failed=std::current_exception();}
    dispatch_group_wait(group,DISPATCH_TIME_FOREVER);
    dispatch_release(group);
    if(failed)std::rethrow_exception(failed);
    if(job.error)std::rethrow_exception(job.error);
    return std::move(job.draft);
}

// A rotation directory is never active until the final atomic swap. Stage
// up to four independent, already authenticated files at a time. Each file
// still has its own full sync. The directory needs one full sync after the
// whole group has joined. The live journal never uses this path.
class RotationFiles {
    struct File {
        std::string name;
        Bytes bytes;
        std::exception_ptr error;
    };
    Handle& dir;
    std::array<File,4> files{};
    size_t count=0;
    void flush() {
        if(!count)return;
        dispatch_apply_f(count,dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),this,
            [](void* context,size_t i) noexcept {
                auto& batch=*static_cast<RotationFiles*>(context);
                auto& f=batch.files[i];
                try {
                    writeDraft(batch.dir,f.name.c_str(),f.bytes);
                } catch(...) {f.error=std::current_exception();}
            });
        for(size_t i=0;i<count;++i){
            if(files[i].error)std::rethrow_exception(files[i].error);
            files[i]={};
        }
        count=0;
    }
public:
    explicit RotationFiles(Handle& folder):dir(folder){}
    void append(std::string name,Bytes data) {
        files[count++]={std::move(name),std::move(data),{}};
        if(count==files.size())flush();
    }
    void finish() {
        flush();
        dir.persist();
    }
};

Bytes loadFile(int dir,const char* name,U64 limit) {
    auto h=ordinary(dir,name,O_RDONLY);
    auto length=h.info(false).st_size;
    check(length>=0 && U64(length)<=limit,EIO,"invalid journal size");
    Bytes bytes{ };
    bytes.resize(U64(length));
    size_t used=0;
    while(used<bytes.size()){
        auto n=read(h.fd,bytes.data()+used,bytes.size()-used);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)fail(EIO,"short journal read");
        used+=U64(n);
    }
    return bytes;
}
Digest authenticate(const Digest& secret,View content) {
    Digest result;
    CCHmac(kCCHmacAlgSHA256,secret.data(),secret.size(),content.data(),content.size(),result.data());
    return result;
}
std::string stamp(U64 n) {
    std::array<char,24> buf{};
    snprintf(buf.data(),buf.size(),"b%016llx",static_cast<unsigned long long>(n));
    return buf.data();
}
std::string hex(View hash) {
    std::string out;
    constexpr std::string_view nums="0123456789abcdef";
    for(auto c:hash){out+=nums[c>>4];out+=nums[c&15];}
    return out;
}
std::vector<std::string> members(int fd) {
    auto d=openDirectory(fd,".",false);
    auto p=fdopendir(d.fd);
    if(!p)fail(errno,"cannot enumerate journal");
    d.fd=-1;
    std::unique_ptr<DIR,int(*)(DIR*)> closeDir(p,closedir);
    std::vector<std::string> names;
    for(;;) {
        errno=0;
        auto e=readdir(p);
        if(!e){if(errno)fail(errno,"error listing journal");break;}
        std::string name(e->d_name);
        if(name!="." && name!="..")names.push_back(std::move(name));
        check(names.size()<=65536,EFBIG,"journal session too large");
    }
    std::sort(names.begin(),names.end());
    return names;
}

struct Batch {
    Pages pages;
    Receipts issued;
    Releases freed;
    Digest mac{};
};
void tack(Bytes& b,View bytes) {
    check(within(frameLimit,b.size(),bytes.size()),EFBIG,"transaction too large");
    b.insert(b.end(),bytes.begin(),bytes.end());
}
void number(Bytes& b,U64 n) {
    auto pos=b.size();
    b.resize(pos+8);
    put64(b,pos,n);
}

Bytes encodeFrame(const Digest& volume,const Digest& key,U64 sequence,const Digest& tip,
                  const Pages& changes,const Receipts& fresh,const Releases& freed,Digest& mac) {
    check(!changes.empty() && changes.size()<=16384 && fresh.size()<=frameRanges &&
          freed.size()<=131072,EIO,"invalid journal counts");
    Bytes wire(8);
    U64 total=0;
    for(auto& r:fresh)total=add(total,r.hashes.size());
    check(total<=framePages,EFBIG,"oversize transaction");
    wire.reserve(136+changes.size()*(8+pageBytes*2)+total*32+16*(freed.size()+fresh.size()));
    copyText(wire,0,"DBWAL001");
    tack(wire,volume);
    number(wire,sequence);tack(wire,tip);
    number(wire,changes.size());number(wire,fresh.size());number(wire,freed.size());
    for(auto& [address,p]:changes) {
        number(wire,address);tack(wire,p.before);tack(wire,p.after);
    }
    for(auto& r:fresh) {
        number(wire,r.base);number(wire,r.hashes.size());
        static_assert(sizeof(Digest)==32);
        if(!r.hashes.empty())tack(wire,View(reinterpret_cast<const uint8_t*>(r.hashes.data()),r.hashes.size()*sizeof(Digest)));
    }
    for(auto f:freed){number(wire,f.base);number(wire,f.length);}
    mac=authenticate(key,wire);
    tack(wire,mac);
    return wire;
}

struct Input {
    View raw;
    View take(U64 n){
        auto part=slice(raw,0,n);
        raw=raw.subspan(n);
        return part;
    }
    U64 next(){return read64(take(8),0);}
};
struct BaseView:Media {
    Media& disk;
    const Pages& pages;
    BaseView(Media& d,const Pages& p):disk(d),pages(p){}
    U64 capacity()const override{return disk.capacity();}
    void read(U64 start,Out out)override {
        disk.read(start,out);
        U64 end=start+out.size();
        for(auto it=pages.lower_bound(start-start%pageBytes);it!=pages.end() && it->first<end;++it){
            auto base=it->first;
            auto l=std::max(base,start),h=std::min(base+pageBytes,end);
            copyIn(out,l-start,slice(it->second.before,l-base,h-l));
        }
    }
};
// Disjoint intervals keep long sequential copies compact. A replacement
// must preserve the digest of *both* surviving neighbours of a hole.
struct Expectations {
    std::map<U64,Receipt> ranges;
    U64 count=0;
    void split(U64 at) {
        auto next=ranges.upper_bound(at);
        if(next==ranges.begin())return;
        auto& r=std::prev(next)->second;
        if(r.base==at || r.end()<=at)return;
        auto n=(at-r.base)/pageBytes;
        Receipt tail{at,{r.hashes.begin()+std::ptrdiff_t(n),r.hashes.end()}};
        r.hashes.resize(n);
        ranges.emplace_hint(next,at,std::move(tail));
    }
    void erase(U64 base,U64 end) {
        if(ranges.empty() || ranges.rbegin()->second.end()<=base)return;
        split(base);split(end);
        auto first=ranges.lower_bound(base),last=ranges.lower_bound(end);
        for(auto it=first;it!=last;++it)count-=it->second.hashes.size();
        ranges.erase(first,last);
    }
    void place(Receipt r) {
        count=add(count,r.hashes.size());
        auto pos=r.base;
        ranges.emplace_hint(ranges.lower_bound(pos),pos,std::move(r));
    }
    void insert(Receipt r) {
        erase(r.base,r.end());
        place(std::move(r));
    }
    void replace(Receipts& received){
        // Erase an old span only once when a sequence of smaller writes
        // covers it. Splitting the old tail for every incoming range makes
        // replay quadratic. Keep individual authenticated receipt boundaries.
        size_t i=0;
        while(i<received.size()){
            size_t past=i+1;
            while(past<received.size() && received[past-1].end()==received[past].base)++past;
            erase(received[i].base,received[past-1].end());
            for(;i<past;++i)place(std::move(received[i]));
        }
    }
    const Digest* lookup(U64 pos)const{
        auto next=ranges.upper_bound(pos);
        if(next==ranges.begin())return nullptr;
        const auto& r=std::prev(next)->second;
        if(pos>=r.end())return nullptr;
        return &r.hashes[(pos-r.base)/pageBytes];
    }
    U64 size()const{return count;}
};
void account(Expectations& expected,Batch& b){
    expected.replace(b.issued);
    for(auto& [pos,p]:b.pages)expected.insert({pos,{digest(p.after)}});
    for(auto f:b.freed)expected.erase(f.base,f.base+f.length);
    check(expected.size()<=verifiedPages && expected.ranges.size()<=1048576,
          EFBIG,"recovery verification exceeds bound");
}
// The mounted writer needs a guard against adopting bad neighbouring
// bytes in a partial update. Keep one location per live run, rather than
// another copy of every data digest. Small page edits keep just the hash.
struct Origins {
    struct Source {
        U64 end,sequence;
        Digest parent,expected;
    };
    std::map<U64,Source> ranges;
    const Source* lookup(U64 base)const{
        auto it=ranges.upper_bound(base);
        if(it==ranges.begin())return nullptr;
        const auto& src=std::prev(it)->second;
        return base<src.end?&src:nullptr;
    }
    void split(U64 base){
        auto next=ranges.lower_bound(base);
        if(next==ranges.begin())return;
        auto& src=std::prev(next)->second;
        if(src.end<=base)return;
        ranges.emplace_hint(next,base,src);src.end=base;
    }
    void erase(U64 first,U64 end){
        split(first);split(end);
        ranges.erase(ranges.lower_bound(first),ranges.lower_bound(end));
    }
    void apply(U64 sequence,const Digest& parent,const Digest& mac,
               const Pages& pages,const Receipts& issued,const Releases& freed){
        for(const auto& r:issued){
            erase(r.base,r.end());
            ranges.emplace(r.base,Source{r.end(),sequence,parent,mac});
        }
        for(const auto& [base,p]:pages){
            erase(base,base+pageBytes);
            ranges.emplace(base,Source{base+pageBytes,hole,{},digest(p.after)});
        }
        for(const auto& f:freed)erase(f.base,f.base+f.length);
        check(ranges.size()<=1048576,EFBIG,"too many tracked recovery ranges");
    }
};

U64 proofEnd(const Receipt& r){return r.end();}
U64 proofEnd(const Origins::Source& r){return r.end;}
template<class Table,class Load>
void validate(Media& media,const Table& expected,Load load) {
    constexpr U64 chunk=1024*1024;
    Bytes scratch(chunk);
    std::array<Digest,chunk/pageBytes> actual;
    for(auto it=expected.ranges.begin();it!=expected.ranges.end();){
        auto start=it->first,end=proofEnd(it->second);
        auto next=std::next(it);
        while(next!=expected.ranges.end() && next->first==end){
            end=proofEnd(next->second);
            ++next;
        }
        U64 loaded=start;
        for(;it!=next;++it){
            auto pos=it->first;
            auto hashes=load(it->first,it->second);
            check(hashes.size()==(proofEnd(it->second)-pos)/pageBytes,EIO,"incomplete page evidence");
            for(auto& hash:hashes){
                if(pos==loaded){
                    U64 n=std::min(chunk,end-pos);
                    media.readFile(pos,Out(scratch).first(n),end);
                    digestPages(View(scratch).first(n),std::span(actual).first(n/pageBytes));
                    loaded+=n;
                }
                check(actual[((pos-start)%chunk)/pageBytes]==hash,
                      EIO,"committed data changed, preserve evidence");
                pos+=pageBytes;
            }
        }
    }
}

void checkTorn(Media& raw,const Pages& pending){
    Page observed;
    for(auto& [base,p]:pending){
        raw.read(base,observed);
        for(U64 at=0;at<pageBytes;at+=512) {
            auto now=slice(observed,at,512);
            check(same(now,slice(p.before,at,512)) || same(now,slice(p.after,at,512)),
                  EIO,"unrecognized sector; manual review required");
        }
    }
}
} // namespace

struct Ledger::Impl {
    Media& disk;
    Handle root,home,lease,dir;
    Draft pendingDraft;
    Digest key{},volume{},tip{},next{},lastParent{};
    U64 sequence=0,recorded=0,receipts=0,rotateAt=rotationMinimum;
    U64 proofBytes=0;
    bool prepared=false,loaded=false,adopt=false;
    Origins live;
    std::string path;
    explicit Impl(const std::string& local,Media& drive,bool preview=false):disk(drive),path(local) {
        check(!local.empty() && local[0]=='/' && local.find('\0')==std::string::npos,EINVAL,"invalid log path");
        root=openDirectory(AT_FDCWD,local.c_str(),false);
        auto identifier=disk.get(0,512);
        (void)Geometry::from(identifier,disk.capacity());
        number(identifier,disk.capacity());
        volume=digest(identifier);
        if(preview){
            home=openDirectory(root.fd,hex(volume).c_str(),false);
            lease=ordinary(home.fd,"lease",O_RDONLY);
            if(flock(lease.fd,LOCK_NB|LOCK_SH)<0)fail(EBUSY,"journal is in use");
            auto bytes=loadFile(home.fd,"key",32);
            check(bytes.size()==32,EIO,"invalid recovery key");
            copyIn(key,0,bytes);
            dir=openDirectory(home.fd,"session",false);
            return;
        }
        home=openDirectory(root.fd,hex(volume).c_str(),true);
        root.persist();
        lease=ordinary(home.fd,"lease",O_RDWR|O_CREAT);
        if(flock(lease.fd,LOCK_NB|LOCK_EX)<0)fail(EBUSY,"another instance owns this volume");
        if(!exists(home.fd,"key")) {
            check(!exists(home.fd,"session") && !exists(home.fd,"finished") && !exists(home.fd,"rotation"),EIO,"missing recovery key");
            removeFile(home.fd,"building");
            arc4random_buf(key.data(),key.size());
            saveFrame(home,"key",key);
        }else{
            auto bytes=loadFile(home.fd,"key",32);
            check(bytes.size()==32,EIO,"invalid recovery key");
            copyIn(key,0,bytes);
        }
        if(exists(home.fd,"rotation")) {
            check(exists(home.fd,"session"),EIO,"missing active journal during rotation");
            tidy("rotation");
        }
        tidy();
        openSession();
    }
    ~Impl(){volatile auto* p=key.data();for(size_t i=0;i<key.size();++i)p[i]=0;}
    void openSession(){
        dir=openDirectory(home.fd,"session",true);
        home.persist();
    }
    void bound()const {
        auto reopened=openDirectory(AT_FDCWD,path.c_str(),false);
        auto expectedHome=openDirectory(reopened.fd,hex(volume).c_str(),false);
        auto expectedDir=openDirectory(expectedHome.fd,"session",false);
        auto a=dir.info(true),b=expectedDir.info(true);
        check(a.st_dev==b.st_dev && a.st_ino==b.st_ino && same(loadFile(home.fd,"key",32),key),
              EIO,"recovery directory changed");
    }
    void tidy(const char* folder="finished"){
        if(!exists(home.fd,folder))return;
        auto old=openDirectory(home.fd,folder,false);
        for(auto& name:members(old.fd)){
            if(name=="building" && std::string_view(folder)=="rotation"){
                removeFile(old.fd,"building");continue;
            }
            check(name.size()==17 && name[0]=='b' && name.find_first_not_of("0123456789abcdef")==std::string::npos,
                  EIO,"unexpected recovery content");
            removeFile(old.fd,name.c_str());
        }
        if(unlinkat(home.fd,folder,AT_REMOVEDIR)<0)fail(errno,"journal cleanup failed");
        home.persist();
    }
    void retire(){
        bound();
        check(!prepared,EIO,"active journal");
        publish(home.fd,"session","finished");
        home.persist();
        dir=Handle{};
        sequence=0;recorded=0;receipts=0;proofBytes=0;rotateAt=rotationMinimum;tip={};adopt=false;live={};
        tidy();
    }
    Batch parse(const char* name,U64 seq,const Digest& prev,int source=-1)const {
        auto wire=loadFile(source<0?dir.fd:source,name,frameLimit);
        check(wire.size()>=136,EIO,"short journal header");
        auto body=View(wire).first(wire.size()-32);
        auto mac=authenticate(key,body);
        check(same(View(wire).last(32),mac),EIO,"journal authentication failed");
        Input input{body};
        check(has(input.take(8),0,"DBWAL001") && same(input.take(32),volume) &&
              input.next()==seq && same(input.take(32),prev),EIO,"journal identity or sequence changed");
        auto edits=input.next(),streams=input.next(),freeCount=input.next();
        check(edits && edits<=16384 && streams<=frameRanges && freeCount<=131072,EIO,"journal count out of bounds");
        Batch batch;
        batch.mac=mac;
        auto address=[&](U64 base,U64 n){
            check(n && !(base%pageBytes) && !(n%pageBytes) && within(disk.capacity(),base,n),EIO,"bad logged address");
        };
        for(U64 i=0;i<edits;++i) {
            auto base=input.next();
            address(base,pageBytes);
            auto [it,added]=batch.pages.try_emplace(base);
            check(added,EIO,"duplicate sector in transaction");
            copyIn(it->second.before,0,input.take(pageBytes));
            copyIn(it->second.after,0,input.take(pageBytes));
        }
        U64 count=0;
        for(U64 i=0;i<streams;++i) {
            auto base=input.next(),n=input.next();
            count=add(count,n);
            check(count<=framePages,EIO,"payload size too large");
            address(base,mul(n,pageBytes));
            auto& record=batch.issued.emplace_back(Receipt{base,{}});
            record.hashes.resize(n);
            auto bytes=input.take(mul(n,sizeof(Digest)));
            std::memcpy(record.hashes.data(),bytes.data(),bytes.size());
        }
        for(U64 i=0;i<freeCount;++i){
            auto base=input.next(),n=input.next();
            address(base,n);batch.freed.push_back({base,n});
        }
        check(input.raw.empty(),EIO,"journal trailing bytes");
        return batch;
    }
    bool streaming()const {
        return disk.capacity()>=(16ull<<30) && proofBytes>=(32ull<<20) && proofBytes>=recorded/3;
    }
    bool maintenanceDue()const {
        if(streaming())return journal_limits::due(sequence,recorded,receipts);
        return sequence>=1024 || recorded>=rotateAt || receipts>=200000;
    }
    void checkBefore(const Pages& pages)const {
        // Metadata pages are checked directly. Only a partial write to a
        // previously streamed page needs a local, authenticated frame.
        U64 loadedFrame=hole;
        Expectations cached;
        for(const auto& [base,p]:pages){
            const auto* origin=live.lookup(base);
            if(!origin)continue;
            const auto* prior=&origin->expected;
            if(origin->sequence!=hole){
                if(loadedFrame!=origin->sequence){
                    auto batch=parse(stamp(origin->sequence).c_str(),origin->sequence,origin->parent);
                    check(batch.mac==origin->expected,EIO,"changed recovery source");
                    cached={};account(cached,batch);loadedFrame=origin->sequence;
                }
                prior=cached.lookup(base);
            }
            check(prior && digest(p.before)==*prior,EIO,"prior data changed before edit");
        }
    }
    // A 64 GiB transfer carries 512 MiB of page digests. Keep only the
    // live interval index and decode one source frame at a time. Small
    // histories retain the direct in-memory path. Both paths authenticate
    // the complete chain, including retired extents, before verification.
    struct Proof:Origins {
        const Impl* owner=nullptr;
        U64 count=0,issuedBytes=0,cachedSequence=hole;
        bool resident=false;
        Expectations cache;
        U64 size()const{return count;}
        std::span<const Digest> hashes(U64 base,const Source& source) {
            check(source.end>base && (source.end-base)%pageBytes==0,EIO,"invalid proof span");
            if(source.sequence==hole){
                check(source.end-base==pageBytes,EIO,"invalid single page proof");
                return {&source.expected,1};
            }
            if(!resident && source.sequence!=cachedSequence){
                auto batch=owner->parse(stamp(source.sequence).c_str(),source.sequence,source.parent);
                check(batch.mac==source.expected,EIO,"replaced recovery source");
                cache={};
                account(cache,batch);
                cachedSequence=source.sequence;
            }
            auto p=cache.ranges.upper_bound(base);
            check(p!=cache.ranges.begin(),EIO,"missing live receipt");
            const auto& r=std::prev(p)->second;
            check(base>=r.base && source.end<=r.end(),EIO,"short live receipt");
            return std::span<const Digest>(r.hashes).subspan((base-r.base)/pageBytes,
                                                             (source.end-base)/pageBytes);
        }
        void verify(Media& media){
            validate(media,*this,[this](U64 base,const Source& src){return hashes(base,src);});
        }
    };
    Proof expectations(U64 count,Digest& last)const {
        Proof result;
        result.owner=this;
        result.resident=recorded<=rotationMaximum;
        last={};
        for(U64 i=0;i<count;++i){
            auto batch=parse(stamp(i).c_str(),i,last);
            result.apply(i,last,batch.mac,batch.pages,batch.issued,batch.freed);
            for(const auto& r:batch.issued)
                result.issuedBytes=add(result.issuedBytes,mul(r.hashes.size(),sizeof(Digest)));
            if(result.resident)account(result.cache,batch);
            last=batch.mac;
        }
        for(const auto& [base,src]:result.ranges)
            result.count=add(result.count,(src.end-base)/pageBytes);
        check(!result.resident || result.cache.size()==result.count,EIO,"journal index mismatch");
        return result;
    }
};
Ledger::Ledger(const std::string& path,Media& m):state(std::make_unique<Impl>(path,m)){}
Ledger::~Ledger()=default;
bool Ledger::ownsDirty() const{return state->adopt;}
bool Ledger::hasHistory() const {
    return state->dir.fd>=0 && !members(state->dir.fd).empty();
}
bool Ledger::review(const std::string& root,Media& raw){
    Impl log(root,raw,true);
    auto proof=examine(log,false);
    return proof.adoptDirty || exists(log.dir.fd,"pending");
}
Recovery Ledger::recover(){return examine(*state,true);}
// A verified writer retired its session. An idle writer may still have
// an empty one. Keep the exclusive lease and never replay in this transition.
void Ledger::beginClean(){
    auto& s=*state;
    check(s.loaded && !s.prepared && !s.sequence && !s.adopt,EBUSY,"unfinished journal");
    if(s.dir.fd<0)s.openSession();
    s.bound();
    check(!hasHistory(),EBUSY,"unexpected recovery data");
}
Recovery Ledger::examine(Impl& s,bool apply){
    check(!s.loaded,EBUSY,"journal already opened");
    s.bound();
    // An unpublished scratch file has never authorized a device write.
    if(apply)removeFile(s.dir.fd,"building");
    auto files=members(s.dir.fd);
    if(!apply)std::erase(files,"building");
    bool pending=!files.empty() && files.back()=="pending";
    if(pending)files.pop_back();
    for(size_t i=0;i<files.size();++i)check(files[i]==stamp(i),EIO,"missing recovery batch");
    Recovery result;
    s.sequence=files.size();
    for(auto& name:files) {
        auto frame=ordinary(s.dir.fd,name.c_str(),O_RDONLY);
        s.recorded=add(s.recorded,U64(frame.info(false).st_size));
    }
    if(pending || s.sequence) {
        auto expected=s.expectations(s.sequence,s.tip);
        Batch change;
        if(pending)change=s.parse("pending",s.sequence,s.tip);
        checkTorn(s.disk,change.pages);
        BaseView before(s.disk,change.pages);
        expected.verify(before);
        s.proofBytes=expected.issuedBytes;
        result.verified=expected.size();
        s.receipts=expected.ranges.size();
        Inspector checkView(before);
        U64 marker=translate(checkView.g,checkView.mft.need(dataType),3*checkView.g.record).physical;
        bool known=s.sequence && expected.lookup(marker-marker%pageBytes);
        (void)audit(checkView,known);
        s.adopt=known && checkView.dirty();
        if(!apply){
            (void)checkView.directory(checkView.slot(5));
            result.adoptDirty=s.adopt;
            s.bound();
            return result;
        }
        if(pending){
            s.bound();
            for(auto& [address,edit]:change.pages)s.disk.write(address,edit.before);
            s.disk.sync();
            for(auto& [address,edit]:change.pages)
                check(same(s.disk.get(address,pageBytes),edit.before),EIO,"rollback not durable");
            removeFile(s.dir.fd,"pending");s.dir.persist();
            result.rolledBack=true;
        }
        s.live.ranges=std::move(expected.ranges);
        if(!s.adopt && s.sequence){s.retire();s.openSession();}
    }
    s.loaded=true;
    result.adoptDirty=s.adopt;
    return result;
}
void Ledger::prepare(const Pages& changes,const Receipts& fresh,const Releases& freed) {
    frame(changes,fresh,freed,nullptr);
}
void Ledger::protect(Media& device,const Pages& changes,const Receipts& fresh,const Releases& freed) {
    // Rotation reads the committed generation. Use the serial path so no
    // speculative device operation can overlap it.
    // Small project saves can use the same overlap as streaming transfers.
    if(&device!=&state->disk || state->maintenanceDue())
        return Witness::protect(device,changes,fresh,freed);
    frame(changes,fresh,freed,&device);
}
void Ledger::frame(const Pages& changes,const Receipts& fresh,const Releases& freed,Media* device) {
    auto& s=*state;
    check(s.loaded && s.dir.fd>=0 && !s.prepared && s.sequence<65534,EIO,"invalid journal state");
    s.bound();
    // At most one final transaction can exceed these soft bounds. Keep
    // plenty of room for it under the decoder's hard memory limits.
    s.checkBefore(changes);
    if(s.maintenanceDue())rotate(true);
    auto wire=encodeFrame(s.volume,s.key,s.sequence,s.tip,changes,fresh,freed,s.next);
    s.pendingDraft=saveFrame(s.dir,"pending",wire,device);
    if(device)s.bound();
    s.pendingDraft.verify(s.dir,"pending");
    s.recorded=add(s.recorded,wire.size());
    for(const auto& r:fresh)s.proofBytes=add(s.proofBytes,mul(r.hashes.size(),sizeof(Digest)));
    s.receipts=add(s.receipts,changes.size()+fresh.size()+freed.size());
    s.prepared=true;
    // No subsequent edit is allowed until confirmation succeeds. On a
    // failed commit the next mount reconstructs the index from disk.
    s.live.apply(s.sequence,s.tip,s.next,changes,fresh,freed);
}
void Ledger::confirm(){
    auto& s=*state;
    check(s.prepared,EIO,"missing prepared batch");
    s.bound();
    s.pendingDraft.verify(s.dir,"pending");
    publish(s.dir.fd,"pending",stamp(s.sequence).c_str());
    s.dir.persist();
    s.pendingDraft=Draft{};
    s.lastParent=s.tip;s.tip=s.next;++s.sequence;s.prepared=false;
}
void Ledger::verifyCommitted(){
    auto& s=*state;
    check(s.loaded && !s.prepared && s.sequence,EIO,"incomplete journal");
    s.bound();
    Digest last;
    auto expected=s.expectations(s.sequence,last);
    check(last==s.tip,EIO,"journal content changed");
    expected.verify(s.disk);
}
void Ledger::checkpoint(){rotate(false);}
void Ledger::rotate(bool automatic){
    // A checkpoint drops previous proofs only after a full device read.
    // Automatic maintenance may instead retain EVERY live proof, in the
    // existing format. Recovery, explicit checkpoints and clean close
    // continue to check the corresponding contents against the device.
    auto& s=*state;
    check(s.loaded && !s.prepared && s.sequence,EIO,"incomplete journal");
    s.bound();
    Digest previous;
    auto expected=s.expectations(s.sequence,previous);
    check(previous==s.tip,EIO,"journal content changed");
    // Leave space for several complete batches. For a growing workload
    // that cannot shrink enough, use the original verified checkpoint.
    const bool retain=automatic && (s.streaming() ?
        journal_limits::retain(expected.size(),expected.ranges.size()) :
        expected.size()<=proofBudget/sizeof(Digest) && expected.ranges.size()<=100000);
    if(!retain){
        expected.verify(s.disk);
        expected={};
    }
    Inspector inspected(s.disk);
    check(inspected.recognizedState() && inspected.dirty(),EIO,"cannot checkpoint a clean volume");
    auto& g=inspected.g;
    U64 first=translate(g,inspected.mft.need(dataType),3*g.record).physical;
    U64 second=g.mirror*g.cluster+3*g.record;
    Pages anchors;
    for(U64 pos:{first,second}) {
        U64 page=pos-pos%pageBytes;
        auto& entry=anchors[page];
        s.disk.read(page,entry.before);
        entry.after=entry.before;
    }
    check(same(slice(anchors.at(first-first%pageBytes).before,first%pageBytes,g.record),
               slice(anchors.at(second-second%pageBytes).before,second%pageBytes,g.record)),
          EIO,"cannot checkpoint diverged volume records");
    if(retain){
        // The dirty marker and its mirror are written into each packed
        // frame. Never substitute disk bytes for an authenticated hash.
        for(auto& [base,p]:anchors){
            auto it=expected.ranges.find(base);
            check(it!=expected.ranges.end() && it->second.end==base+pageBytes &&
                  expected.hashes(base,it->second).front()==digest(p.after),EIO,"anchor changed before compaction");
        }
    }
    check(!exists(s.home.fd,"rotation"),EIO,"unfinished journal rotation");
    auto next=openDirectory(s.home.fd,"rotation",true);
    Digest tip{},parent{};
    Origins packed;
    U64 sequence=0,recorded=0,receipts=0;
    RotationFiles drafts(next);
    auto it=expected.ranges.begin();
    do {
        // Build the authenticated chain in order. No task handles the key,
        // the device, or an entry in the active journal.
        Receipts kept;
        U64 count=0;
        while(it!=expected.ranges.end() && kept.size()<frameRanges){
            auto span=expected.hashes(it->first,it->second);
            check(!span.empty() && span.size()<=framePages,EIO,"invalid retained range");
            if(count+span.size()>framePages)break;
            count+=span.size();
            kept.push_back({it->first,{span.begin(),span.end()}});
            ++it;
        }
        parent=tip;
        auto wire=encodeFrame(s.volume,s.key,sequence,parent,anchors,kept,{},tip);
        recorded=add(recorded,wire.size());
        receipts=add(receipts,kept.size()+anchors.size());
        drafts.append(stamp(sequence),std::move(wire));
        ++sequence;
    }while(it!=expected.ranges.end());
    drafts.finish();

    // Read back the durable candidate in chain order before publishing.
    // The last MAC must agree with the in-memory encoding, and each digest
    // and dirty marker must match the authenticated source generation.
    Digest restored{};
    auto original=expected.ranges.begin();
    for(U64 i=0;i<sequence;++i){
        auto checkFrame=s.parse(stamp(i).c_str(),i,restored,next.fd);
        check(checkFrame.pages.size()==anchors.size() && checkFrame.freed.empty(),
              EIO,"checkpoint readback failed");
        for(auto& [pos,p]:checkFrame.pages){
            auto a=anchors.find(pos);
            check(a!=anchors.end() && a->second.before==p.before && a->second.after==p.after,
                  EIO,"checkpoint anchor mismatch");
        }
        for(auto& r:checkFrame.issued){
            check(original!=expected.ranges.end() && r.base==original->first,EIO,"lost recovery range");
            auto hashes=expected.hashes(original->first,original->second);
            check(std::equal(hashes.begin(),hashes.end(),r.hashes.begin(),r.hashes.end()),
                  EIO,"lost recovery digest");
            ++original;
        }
        packed.apply(i,restored,checkFrame.mac,checkFrame.pages,checkFrame.issued,checkFrame.freed);
        restored=checkFrame.mac;
    }
    check(restored==tip && original==expected.ranges.end(),EIO,"incomplete checkpoint");
    s.home.persist();
    s.bound();
    auto staged=next.info(true);
    auto current=openDirectory(s.home.fd,"rotation",false).info(true);
    check(staged.st_dev==current.st_dev && staged.st_ino==current.st_ino &&
          members(next.fd).size()==sequence,EIO,"unexpected checkpoint directory");
    if(renameatx_np(s.home.fd,"rotation",s.home.fd,"session",RENAME_SWAP)<0)
        fail(errno,"cannot activate journal checkpoint");
    s.home.persist();
    s.dir=std::move(next);
    s.lastParent=parent;s.tip=tip;s.sequence=sequence;
    s.recorded=recorded;s.receipts=receipts;s.live=std::move(packed);
    s.proofBytes=mul(expected.size(),sizeof(Digest));
    // Four GiB of data produces 32 MiB of page digests. Leave another
    // 16 MiB for the accompanying metadata and transaction headers.
    s.rotateAt=std::clamp(add(recorded,rotationSpace),rotationMinimum,rotationMaximum);
    s.bound();
    s.tidy("rotation");
}

void Ledger::complete(){
    auto& s=*state;
    check(s.loaded && !s.prepared && s.sequence,EIO,"unverified close");
    auto last=s.parse(stamp(s.sequence-1).c_str(),s.sequence-1,
                      s.sequence>1?s.lastParent:Digest{});
    Expectations final;
    account(final,last);
    validate(s.disk,final,[](U64,const Receipt& r){return std::span<const Digest>(r.hashes);});
    Inspector verified(s.disk);
    check(last.mac==s.tip && verified.recognizedState() && !verified.dirty(),EIO,"incomplete clean close");
    s.retire();
}
} // namespace db
